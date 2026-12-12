#!/usr/bin/env python3
"""
horuseye: in-switch detection of abnormal traffic bursts. Every IPv4 TCP/UDP packet leaves through
the port it arrived on, and the packet that ends an abnormal burst leaves with its Ethernet source
address set to ab:ab:ab:ab:ab:ab. Which packets carry that mark is checked against the Reference
below.

What a switch must do, per IPv4 TCP/UDP packet:

  * A flow is the 5-tuple, in either direction. It has a slot in each of two buckets and a check
    value, all from hashes of the flow.
  * A burst is a run of a flow's packets with less than a second between them, cut after 14
    packets. A bucket slot holds one burst: its packet count, its total length (the sum of the
    packets' IPv4 total length fields) and when its last packet came. A slot of the first bucket
    also holds the check value of the flow it belongs to.
  * The first bucket's slot is the flow's to use if the flow holds it, or if its holder has been
    silent for a second (or it never had one), in which case the flow becomes the holder.
    Otherwise the packet goes to the flow's slot of the second bucket, which has no holder: every
    flow sent there shares it.
  * In the slot it uses, the packet joins the burst, unless the burst is over: its last packet
    came a second ago or more, or it has 14 packets. Then the packet starts the next burst there.
  * A burst that is over is normal if (the packet's protocol, the burst's count, its total length)
    is inside one of the whitelist's boxes, and abnormal otherwise. The packet that found an
    abnormal burst over is marked.

The whitelist is tofino/experts/horuseye/rules.json: a burst is normal if its total length is under 32,768,
which 14 real packets stay below. The test makes abnormal bursts with a packet whose IPv4 total
length field claims more than that.

Two flows sharing a slot of the first bucket: for the hand-written program the test computes its
hashes; for any other it finds such a pair through the switch itself (a flow that is marked for
ending the abnormal burst of a holder gone silent has that holder's slot).

Not sent on purpose: frames that are not IPv4 TCP/UDP (what happens to them is undefined).
"""

import json
import time
import zlib

from dataclasses import dataclass, field
from pathlib import Path
from socket import inet_aton
from typing import Callable, Optional

from hhh import Crc32
from util import *

RULES_FILE = Path(__file__).resolve().parent.parent / "tofino" / "experts" / "horuseye" / "rules.json"

MARK = bytes([0xAB] * 6)
BURST_PACKETS = 14
SLOTS = 1 << 16
# The burst timeout is a second; the model can take a while over a packet.
QUIET_SEC = 1.8

PROTOCOLS = {"tcp": 6, "udp": 17}

# An IPv4 total length that makes its burst abnormal by itself, small enough for 14 packets' sum
# to stay under 16 bits.
HUGE = 40000
PLAIN_PAYLOAD = 30

CUSTOM_CRC32 = Crc32(0x04C11DB7, False, 0xFFFFFFFF, 0xFFFFFFFF)


def is_hand_written() -> bool:
    return not p4_file().with_suffix(".json").is_file()


@dataclass(frozen=True)
class Slots:
    first: object
    second: object
    check: object


def flow_id(flow: Flow, proto: str) -> tuple:
    ends = sorted([(flow.src_addr, flow.src_port), (flow.dst_addr, flow.dst_port)])
    return (proto, ends[0], ends[1])


# Flows found to share a first-bucket slot, by the slot's stand-in name.
_shared_first_slot: dict[tuple, object] = {}


def unknown_hashes(flow: Flow, proto: str) -> Slots:
    """Every flow alone in its slots, but for the pairs found to share one: right as long as no
    other two flows of a scenario collide."""
    me = flow_id(flow, proto)
    return Slots(_shared_first_slot.get(me, me), me, me)


def hand_written_hashes(flow: Flow, proto: str) -> Slots:
    """The slots tofino/experts/horuseye/p4/horuseye.p4 computes: each end of the flow hashed on its own,
    the two XORed, with CRC-32 for the first bucket and a CRC-32 that is not reflected for the
    second."""

    def end(addr: str, port: int) -> bytes:
        return bytes([PROTOCOLS[proto]]) + inet_aton(addr) + port.to_bytes(2, "big")

    src = end(flow.src_addr, flow.src_port)
    dst = end(flow.dst_addr, flow.dst_port)
    first = (zlib.crc32(src) ^ zlib.crc32(dst)) & (SLOTS - 1)
    second = (CUSTOM_CRC32.hash(src) ^ CUSTOM_CRC32.hash(dst)) & (SLOTS - 1)
    return Slots(first, second, flow_id(flow, proto))


@dataclass
class Burst:
    packets: int = 0
    length: int = 0
    last: float = 0.0
    check: object = None


class Reference:
    def __init__(self, hashes: Callable[[Flow, str], Slots]) -> None:
        with open(RULES_FILE) as f:
            self.rules = json.load(f)
        self.hashes = hashes
        self.first: dict[object, Burst] = {}
        self.second: dict[object, Burst] = {}
        self.now = 10.0

    def quiet(self) -> None:
        self.now += 1.0

    def is_normal(self, protocol: int, burst: Burst) -> bool:
        return any(
            rule["protocol"] == protocol and rule["packets"][0] <= burst.packets <= rule["packets"][1] and rule["bytes"][0] <= burst.length <= rule["bytes"][1]
            for rule in self.rules
        )

    def packet(self, flow: Flow, proto: str, length: int) -> bool:
        """Whether the packet leaves marked."""
        self.now += 0.001
        slots = self.hashes(flow, proto)
        first = self.first.setdefault(slots.first, Burst(last=-1.0))
        second = self.second.setdefault(slots.second, Burst(last=-1.0))

        def silent(burst: Burst) -> bool:
            return self.now - burst.last >= 1.0

        def start(burst: Burst) -> None:
            burst.packets, burst.length, burst.last = 1, length, self.now

        def join(burst: Burst) -> None:
            burst.packets, burst.length, burst.last = burst.packets + 1, (burst.length + length) & 0xFFFF, self.now

        if first.check == slots.check or silent(first):
            burst = first
            first.check = slots.check
        else:
            burst = second

        was = Burst(burst.packets, burst.length)
        over = silent(burst) or burst.packets >= BURST_PACKETS
        if over:
            start(burst)
        else:
            join(burst)
        return over and was.packets != 0 and not self.is_normal(PROTOCOLS[proto], was)


@dataclass
class Sent:
    flow: Flow
    proto: str
    length: int
    frame: bytes
    expect_mark: bool
    what: str = ""


class Scenario:
    """Packets sent back to back (so no burst times out within a batch), checked together."""

    def __init__(self, ports: Ports, port: int, reference: Reference) -> None:
        self.ports = ports
        self.port = port
        self.reference = reference
        self.batch: list[Sent] = []
        self.next_id = 1

    def send(self, flow: Flow, proto: str = "udp", claimed_length: Optional[int] = None, what: str = "") -> None:
        l4 = UDP(sport=flow.src_port, dport=flow.dst_port) if proto == "udp" else TCP(sport=flow.src_port, dport=flow.dst_port)
        ip = IP(src=flow.src_addr, dst=flow.dst_addr, id=self.next_id)
        if claimed_length is not None:
            ip.len = claimed_length
        pkt = Ether(dst=DST_MAC, src=SRC_MAC) / ip / l4 / bytes(PLAIN_PAYLOAD)
        frame = bytes(pkt)
        frame += bytes(max(0, 60 - len(frame)))
        length = int.from_bytes(frame[16:18], "big")
        self.batch.append(Sent(flow, proto, length, frame, self.reference.packet(flow, proto, length), what or f"packet {self.next_id}"))
        self.next_id += 1

    def check(self) -> list[bool]:
        """Sends the batch; returns which packets came back marked."""
        for sent in self.batch:
            self.ports.port_to_socket[self.port].send(sent.frame)
            time.sleep(0.02)
        by_id: dict[int, bytes] = {}
        for r in self.ports.collect(timeout=10, settle=1):
            if r.port != self.port:
                raise TestFailure(f"a frame left through port {r.port}, not {self.port} where it came in")
            by_id[int.from_bytes(r.raw[18:20], "big")] = r.raw

        marks = []
        for sent in self.batch:
            ip_id = int.from_bytes(sent.frame[18:20], "big")
            got = by_id.get(ip_id)
            if got is None:
                raise TestFailure(f"{sent.what} ({sent.flow}) did not come back")
            marked = got[6:12] == MARK
            if got[:6] + got[12:] != sent.frame[:6] + sent.frame[12:] or (not marked and got[6:12] != sent.frame[6:12]):
                raise TestFailure(f"{sent.what} ({sent.flow}) came back changed beyond the mark")
            if marked != sent.expect_mark:
                raise TestFailure(f"{sent.what} ({sent.flow}): {'marked' if marked else 'not marked'}, expected {'a mark' if sent.expect_mark else 'no mark'}")
            marks.append(marked)
        self.batch = []
        return marks

    def quiet(self) -> None:
        time.sleep(QUIET_SEC)
        self.reference.quiet()


def expect_marks(marks: list[bool], expected: list[int], what: str) -> None:
    """A scenario is built to mark exactly these packets (1-based): the Reference agreeing with the
    switch is not enough if the scenario stopped showing what it was written for."""
    got = [i + 1 for i, marked in enumerate(marks) if marked]
    if got != expected:
        raise TestFailure(f"{what}: the scenario was meant to mark packets {expected}, the Reference and the switch mark {got}")
    print(f"    marked: {got if got else 'none'}")


def colliding_flow(hashes: Callable[[Flow, str], Slots], flow: Flow, proto: str) -> Flow:
    """Another flow with the same first-bucket slot and a different second-bucket slot."""
    slots = hashes(flow, proto)
    for _ in range(20_000_000):
        other = build_flow()
        other_slots = hashes(other, proto)
        if other_slots.first == slots.first and other_slots.second != slots.second and other_slots.check != slots.check:
            return other
    raise TestFailure("no colliding flow found")


def frame_of(flow: Flow, ip_id: int, claimed_length: Optional[int] = None) -> bytes:
    ip = IP(src=flow.src_addr, dst=flow.dst_addr, id=ip_id & 0xFFFF)
    if claimed_length is not None:
        ip.len = claimed_length
    frame = bytes(Ether(dst=DST_MAC, src=SRC_MAC) / ip / UDP(sport=flow.src_port, dport=flow.dst_port) / bytes(PLAIN_PAYLOAD))
    return frame + bytes(max(0, 60 - len(frame)))


def discover_colliding_flows(scenario: "Scenario") -> tuple[Flow, Flow]:
    """Two UDP flows sharing a first-bucket slot, found through the switch. A flow is marked when it
    takes a slot whose holder left an abnormal burst and went silent, so many holders are tried
    against many candidates at once: a marked candidate `b` shares a slot with one of the holders,
    and that holder `a` is the one marked after `b` in turn leaves an abnormal burst.
    Leaves `a` holding the slot with a normal one-packet burst, which the Reference is told."""
    FLOWS_AT_ONCE = 800
    MAX_ROUNDS = 20
    sock = scenario.ports.port_to_socket[scenario.port]

    def marked_among(flows: list[Flow], claimed_length: Optional[int] = None) -> list[Flow]:
        for i, flow in enumerate(flows):
            sock.send(frame_of(flow, i, claimed_length))
            if i % 50 == 49:
                time.sleep(0.01)
        received = scenario.ports.collect(timeout=30, settle=2)
        return [flows[int.from_bytes(r.raw[18:20], "big")] for r in received if r.raw[6:12] == MARK]

    for attempt in range(MAX_ROUNDS):
        holders = [build_flow() for _ in range(FLOWS_AT_ONCE)]
        marked_among(holders, HUGE)
        time.sleep(QUIET_SEC)

        candidates = [build_flow() for _ in range(FLOWS_AT_ONCE)]
        sharing_with_a_holder = marked_among(candidates)
        # Every holder's own abnormal burst is over once it sends again.
        marked_among(holders)
        if not sharing_with_a_holder:
            continue
        b = sharing_with_a_holder[0]

        time.sleep(QUIET_SEC)
        sock.send(frame_of(b, 0, HUGE))
        scenario.ports.collect(timeout=10, settle=1)
        time.sleep(QUIET_SEC)
        sharing_with_b = marked_among(holders)
        if len(sharing_with_b) != 1:
            raise TestFailure(f"{len(sharing_with_b)} holders took the slot {b} left, expected one")
        a = sharing_with_b[0]
        print(f"    found in {attempt + 1} round(s) of {FLOWS_AT_ONCE} holders and candidates: {a} and {b}")
        break
    else:
        raise TestFailure(f"no two flows shared a slot in {MAX_ROUNDS} rounds of {FLOWS_AT_ONCE} holders and candidates")

    _shared_first_slot[flow_id(a, "udp")] = _shared_first_slot[flow_id(b, "udp")] = ("shared", flow_id(a, "udp"))
    slots = scenario.reference.hashes(a, "udp")
    scenario.reference.first[slots.first] = Burst(1, int.from_bytes(frame_of(a, 0)[16:18], "big"), scenario.reference.now, slots.check)
    scenario.quiet()
    return a, b


def test(ports: Ports) -> None:
    hashes = hand_written_hashes if is_hand_written() else unknown_hashes
    reference = Reference(hashes)
    port = nf_ports()[2]
    scenario = Scenario(ports, port, reference)

    step("normal bursts: every packet comes back as it was sent, in both protocols")
    for proto in ("udp", "tcp"):
        flow = build_flow()
        for _ in range(2 * BURST_PACKETS + 3):
            scenario.send(flow, proto)
        expect_marks(scenario.check(), [], f"{proto} flow")

    step("a burst is cut at 14 packets: the 15th ends it, and is marked if the burst was abnormal")
    flow = build_flow()
    scenario.send(flow, claimed_length=HUGE)
    for _ in range(15):
        scenario.send(flow)
    expect_marks(scenario.check(), [15], "burst with a huge first packet")

    step("the packet that cuts a burst starts the next one")
    flow = build_flow()
    for _ in range(14):
        scenario.send(flow)
    scenario.send(flow, claimed_length=HUGE)
    for _ in range(14):
        scenario.send(flow)
    expect_marks(scenario.check(), [29], "huge packet cutting a normal burst")

    step("a second of silence ends a burst: the next packet is marked if it was abnormal, and starts a new one")
    flow = build_flow()
    scenario.send(flow)
    scenario.send(flow, claimed_length=HUGE)
    scenario.send(flow)
    expect_marks(scenario.check(), [], "three packets, one huge")
    scenario.quiet()
    scenario.send(flow)
    expect_marks(scenario.check(), [1], "first packet after the silence")
    scenario.quiet()
    scenario.send(flow)
    expect_marks(scenario.check(), [], "the one-packet burst it started was normal")

    step("both directions of a flow are one burst")
    for proto in ("udp", "tcp"):
        flow = build_flow()
        scenario.send(flow, proto, claimed_length=HUGE)
        for i in range(13):
            scenario.send(flow.invert() if i % 2 == 0 else flow, proto)
        scenario.send(flow.invert(), proto)
        expect_marks(scenario.check(), [15], f"{proto} flow, packets alternating direction")

    step("flows do not share bursts")
    a, b = build_flow(), build_flow()
    scenario.send(a, claimed_length=HUGE)
    for _ in range(14):
        scenario.send(b)
    scenario.send(b)
    for _ in range(13):
        scenario.send(a)
    scenario.send(a)
    expect_marks(scenario.check(), [30], "a huge packet in one of two interleaved flows")

    pairs = []
    if is_hand_written():
        for _ in range(3):
            a = build_flow()
            pairs.append((a, colliding_flow(hashes, a, "udp")))
    else:
        step("finding two flows that share a first-bucket slot")
        pairs = [discover_colliding_flows(scenario)] * 3

    step("a flow whose first-bucket slot belongs to another keeps its burst in the second bucket")
    a, b = pairs[0]
    scenario.send(a)
    scenario.send(b, claimed_length=HUGE)
    for _ in range(14):
        scenario.send(b)
    scenario.send(a)
    expect_marks(scenario.check(), [16], "the colliding flow's burst, cut at 14 packets")
    scenario.quiet()

    step("a holder gone silent loses its slot to the next flow, which ends the holder's burst")
    a, b = pairs[1]
    scenario.send(a, claimed_length=HUGE)
    expect_marks(scenario.check(), [], "the holder's abnormal burst")
    scenario.quiet()
    scenario.send(b)
    scenario.send(a)
    scenario.send(b)
    expect_marks(scenario.check(), [1], "the colliding flow's first packet ends the holder's burst")
    scenario.quiet()
    scenario.send(a)
    scenario.send(b)
    expect_marks(scenario.check(), [], "they swap buckets, with normal bursts behind them")
    scenario.quiet()

    step("a holder keeps its slot across the cuts of its bursts")
    a, b = pairs[2]
    for _ in range(15):
        scenario.send(a)
    scenario.send(b, claimed_length=HUGE)
    for _ in range(13):
        scenario.send(a)
    scenario.send(a, claimed_length=HUGE)
    for _ in range(14):
        scenario.send(b)
    for _ in range(14):
        scenario.send(a)
    expect_marks(scenario.check(), [44, 58], "each flow's abnormal burst, in its own bucket")

if __name__ == "__main__":
    run(test)
