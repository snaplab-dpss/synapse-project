#!/usr/bin/env python3
"""
netbeacon: in-switch traffic classification. Every IPv4 TCP/UDP packet leaves through the port it
arrived on, with its class written into the TTL. The class of every packet is checked against the
Reference below, a model of the classifier built from tofino/experts/netbeacon/entries.json. Every feature
is first turned into "range marks" by a ternary lookup, and a tree is one ternary lookup over the
marks of its features.

What a switch must do, per IPv4 TCP/UDP packet:

  * A flow is the 5-tuple, in either direction.
  * Three models: one says from a single packet whether its flow will be long, one classifies a
    single packet, one classifies a flow from its statistics.
  * A flow is tracked from the first of its packets that the first model calls long. That packet
    is classified by the per-packet model, and the flow keeps that class.
  * At its 2nd, 4th, 8th, 32nd, 256th, 512th, 1024th and 2048th packet a tracked flow is
    classified again from its statistics, and keeps the new class (if the model has none for that
    point, the class stays). The 2048th is final: its class is reported as 50 + class and the
    statistics stop.
  * Every packet of a tracked flow leaves with the flow's class; a packet of an untracked flow
    leaves with the class the per-packet model gives it.

Not modelled: two flows sharing a slot, and the idle timeout that lets one flow take the slot of
another. Both need the switch's hash function.

Packets are sent one at a time, so a flow's statistics are never read while one of its packets is
still in the switch.

Not sent on purpose: IPv4 packets that are neither TCP nor UDP (what happens to them is undefined).
"""

import json
import time

from dataclasses import dataclass, replace
from pathlib import Path
from typing import Optional

from util import *

ENTRIES_FILE = Path(__file__).resolve().parent.parent / "tofino" / "experts" / "netbeacon" / "entries.json"
# The NF names its tree files relative to its own directory.
CONTROLLER_ARGS = ("--nf-dir", str(Path(__file__).resolve().parent.parent / "dpdk-nfs" / "netbeacon"))

INFERENCE_POINTS = (2, 4, 8, 32, 256, 512, 1024, 2048)
LONG_FLOW = 50  # A flow-size score above this is a long flow.
DETERMINED = 50  # A class above this is final.
NO_GAP_YET = 0xFFFFFFFF

MASK16 = 0xFFFF
MASK32 = 0xFFFFFFFF

# (table, field, width of the marks in bits). The marks of some features are stored narrower than
# the table entries give them.
PACKET_FEATURES = [
    (3, "ig_md.tcp_window", 48),
    (4, "ig_md.tcp_data_offset", 8),
    (5, "hdr.ipv4.total_len", 144),
    (6, "ig_md.udp_length", 72),
    (7, "hdr.ipv4.ttl", 64),
    (8, "hdr.ipv4.protocol", 8),
    (9, "hdr.ipv4.diffserv", 24),
]

FLOW_FEATURES = [
    (10, "ig_md.bin1", 32),
    (11, "ig_md.bin2", 24),
    (12, "ig_md.pkt_size_avg", 72),
    (13, "ig_md.max_pkt_length", 80),
    (14, "ig_md.min_pkt_length", 48),
    (15, "ig_md.min_ipd", 72),
    (16, "ig_md.pkt_length_power_sum", 80),
]

# A packet may go through the controller, which on the model can take seconds to answer (3.1 s measured).
RX_TIMEOUT_SEC = 10


@dataclass(frozen=True)
class PacketFields:
    src_addr: str
    dst_addr: str
    src_port: int
    dst_port: int
    protocol: int
    total_len: int
    ttl: int
    diffserv: int
    tcp_window: int  # 0 for UDP
    tcp_data_offset: int  # 0 for UDP
    udp_length: int  # 0 for TCP

    def flow(self) -> frozenset:
        return frozenset({(self.src_addr, self.src_port), (self.dst_addr, self.dst_port), self.protocol})


def approximate_square(x: int) -> int:
    """The switch squares a number after keeping only its four most significant bits."""
    dropped = max(x.bit_length() - 4, 0)
    return ((x >> dropped) ** 2 << (2 * dropped)) & MASK32


class Table:
    def __init__(self, entries: list[dict]):
        # The lowest priority number wins; entries without one must not overlap.
        self.prioritised = all(e["priority"] is not None for e in entries)
        self.entries = sorted(entries, key=lambda e: e["priority"]) if self.prioritised else entries

    @staticmethod
    def matches(entry: dict, fields: dict) -> bool:
        for name, match in entry["key"].items():
            if isinstance(match, list):
                value, mask = match
                if (fields[name] ^ value) & mask:
                    return False
            elif fields[name] != match:
                return False
        return True

    def lookup(self, fields: dict) -> Optional[dict]:
        hits = [e for e in self.entries if self.matches(e, fields)]
        if not hits:
            return None
        if not self.prioritised and any(h["data"] != hits[0]["data"] for h in hits):
            raise AssertionError(f"overlapping entries with different results in {hits[0]['table']}")
        return hits[0]["data"]


@dataclass
class TrackedFlow:
    result: int
    packets: int
    total_bytes: int
    bin1: int
    bin2: int
    min_len: int
    max_len: int
    squares: int
    last_seen_us: int
    min_gap_us: int = NO_GAP_YET


class Reference:
    def __init__(self, entries_file: Path = ENTRIES_FILE):
        with open(entries_file) as f:
            entries = json.load(f)

        self.tables: dict[str, Table] = {}
        per_table: dict[str, list[dict]] = {}
        for e in entries:
            per_table.setdefault(e["table"].removeprefix("SwitchIngress."), []).append(e)
        for name, table_entries in per_table.items():
            self.tables[name] = Table(table_entries)

        self.flows: dict[frozenset, TrackedFlow] = {}

    def marks(self, features: list, fields: dict) -> dict:
        marks = {}
        for n, _, width in features:
            hit = self.tables[f"Feat{n}"].lookup(fields)
            marks[f"ig_md.feat{n}_encode"] = hit["ind"] & ((1 << width) - 1) if hit else 0
        return marks

    def in_bin(self, n: int, total_len: int) -> bool:
        value, mask = self.tables[f"pkt_bin{n}"].entries[0]["key"]["hdr.ipv4.total_len"]
        return (total_len ^ value) & mask == 0

    def packet_models(self, p: PacketFields) -> tuple[bool, int]:
        """(is its flow long?, class of this packet alone)"""
        marks = self.marks(
            PACKET_FEATURES,
            {
                "ig_md.tcp_window": p.tcp_window,
                "ig_md.tcp_data_offset": p.tcp_data_offset,
                "hdr.ipv4.total_len": p.total_len,
                "ig_md.udp_length": p.udp_length,
                "hdr.ipv4.ttl": p.ttl,
                "hdr.ipv4.protocol": p.protocol,
                "hdr.ipv4.diffserv": p.diffserv,
            },
        )
        size = self.tables["Flow_Size_Tree"].lookup(marks)
        cls = self.tables["Pkt_Tree"].lookup(marks)
        return (size is not None and size["result"] > LONG_FLOW, cls["result"] if cls else 0)

    def flow_model(self, flow: TrackedFlow) -> Optional[int]:
        n = flow.packets
        avg = flow.total_bytes >> (n.bit_length() - 1)
        # Mean of the squares minus the square of the mean. Lengths were divided by 4 before being
        # squared, hence the factor 16.
        mean_of_squares = (flow.squares * 16 // n) & MASK32
        variance = (mean_of_squares - approximate_square(avg)) & MASK32

        fields = {
            "ig_md.total_pkts": n,
            "ig_md.bin1": flow.bin1,
            "ig_md.bin2": flow.bin2,
            "ig_md.pkt_size_avg": avg,
            "ig_md.max_pkt_length": flow.max_len,
            "ig_md.min_pkt_length": flow.min_len,
            "ig_md.min_ipd": flow.min_gap_us,
            "ig_md.pkt_length_power_sum": variance,
        }
        marks = self.marks(FLOW_FEATURES, fields)
        marks["ig_md.total_pkts"] = n
        hit = self.tables["Flow_Tree"].lookup(marks)
        return hit["result"] if hit else None

    def classify(self, p: PacketFields, now_us: int) -> int:
        """The class the packet must leave with. `now_us`: when it reached the switch."""
        long_flow, packet_class = self.packet_models(p)
        flow = self.flows.get(p.flow())

        if flow is None:
            if long_flow:
                self.flows[p.flow()] = TrackedFlow(
                    result=packet_class,
                    packets=1,
                    total_bytes=p.total_len,
                    bin1=int(self.in_bin(1, p.total_len)),
                    bin2=int(self.in_bin(2, p.total_len)),
                    min_len=p.total_len,
                    max_len=p.total_len,
                    squares=approximate_square(p.total_len >> 2),
                    last_seen_us=now_us,
                )
            return packet_class

        if flow.result < DETERMINED:
            flow.packets = (flow.packets + 1) & MASK16
            flow.total_bytes = (flow.total_bytes + p.total_len) & MASK32
            flow.bin1 = (flow.bin1 + self.in_bin(1, p.total_len)) & MASK16
            flow.bin2 = (flow.bin2 + self.in_bin(2, p.total_len)) & 0xFF
            flow.min_len = min(flow.min_len, p.total_len)
            flow.max_len = max(flow.max_len, p.total_len)
            flow.squares = (flow.squares + approximate_square(p.total_len >> 2)) & MASK32
            flow.min_gap_us = min(flow.min_gap_us, (now_us - flow.last_seen_us) & MASK32)
            flow.last_seen_us = now_us

            if flow.packets in INFERENCE_POINTS:
                result = self.flow_model(flow)
                if result is not None:
                    flow.result = result

        return flow.result if flow.result != 0 else packet_class


# The expert's clocks are the low bits of the switch's nanosecond clock, so they wrap every 2^32 ns.
# Two consequences, both tolerated below:
#   * for the first 2^28 ns of each period a never-used slot looks recently used, and a new flow is
#     not tracked from its first packet;
#   * the gap between two packets that straddle a wrap is not seen.
CLOCK_PERIOD_NS = 1 << 32
UNTRACKED_WINDOW_NS = 1 << 28


@dataclass
class Shape:
    """A flow: packet i carries payloads[i % len] bytes; with `both_ways`, odd packets go in the
    reverse direction. `pace`: seconds between packets (0: as fast as the switch answers)."""

    name: str
    proto: str
    payloads: tuple[int, ...]
    packets: int = 40
    pace: float = 0
    both_ways: bool = False


def packet(flow: Flow, shape: Shape, i: int) -> Packet:
    if shape.both_ways and i % 2:
        flow = flow.invert()
    return build_packet(flow=flow, payload=b"x" * shape.payloads[i % len(shape.payloads)], proto=shape.proto)


def fields_of(pkt: Packet) -> PacketFields:
    ip = pkt[IP]
    if TCP in pkt:
        tcp = pkt[TCP]
        return PacketFields(ip.src, ip.dst, tcp.sport, tcp.dport, ip.proto, ip.len, ip.ttl, ip.tos, tcp.window, tcp.dataofs, 0)
    udp = pkt[UDP]
    return PacketFields(ip.src, ip.dst, udp.sport, udp.dport, ip.proto, ip.len, ip.ttl, ip.tos, 0, 0, udp.len)


def classify(ports: Ports, port: int, pkt: Packet) -> int:
    """Sends `pkt`; it must come back on `port`, untouched but for the class. Returns the class.
    The destination MAC is not looked at: the expert uses it as scratch space."""
    ports.send(port, pkt)
    received = ports.collect(timeout=RX_TIMEOUT_SEC, settle=0)
    if len(received) != 1 or received[0].port != port:
        raise TestFailure(f"expected one packet back on port {port}, got {[(r.port, pkt_to_string(r.pkt)) for r in received]}")
    got = received[0].pkt

    expected = pkt.copy()
    expected[Ether].dst = got[Ether].dst
    expected[IP].ttl = got[IP].ttl
    assert_equal_packets(Ether(bytes(expected)), got, [HeaderField.IP_CHECKSUM])
    return got[IP].ttl


def as_string(classes: list[int]) -> str:
    return " ".join(map(str, classes)) if max(classes) > 9 else "".join(map(str, classes))


def expected_classes(reference: Reference, shape: Shape, pkts: list[Packet], sent_ns: list[int]) -> list[list[int]]:
    """The class sequences the switch may answer with: what the reference says and, for the expert,
    what it says if the first gap went unseen. The scenario must not hinge on timing the test
    cannot control: gaps half or twice as long must not change what the reference says."""
    sent_us = [t // 1000 for t in sent_ns]
    first = fields_of(pkts[0])
    variants = {
        "as sent": sent_us,
        "gaps halved": [t // 2 for t in sent_us],
        "gaps doubled": [t * 2 for t in sent_us],
        "first gap unseen": [sent_us[0] + (1 << 31)] + sent_us[1:],
    }

    outcomes = {}
    for name, times in variants.items():
        # A fresh flow per variant: the same packets between other addresses.
        fresh = {first.src_addr: f"10.{len(outcomes)}.0.1", first.dst_addr: f"10.{len(outcomes)}.0.2"}
        outcomes[name] = [
            reference.classify(replace(f, src_addr=fresh[f.src_addr], dst_addr=fresh[f.dst_addr]), t) for f, t in zip(map(fields_of, pkts), times)
        ]

    for name in ("gaps halved", "gaps doubled"):
        if outcomes[name] != outcomes["as sent"]:
            raise TestFailure(f"{shape.name}: the scenario depends on timing ({name}: {as_string(outcomes[name])}, as sent: {as_string(outcomes['as sent'])})")

    return [outcomes["as sent"]] + ([outcomes["first gap unseen"]] if is_hand_written() else [])


def is_hand_written() -> bool:
    return not p4_file().with_suffix(".json").is_file()


# When a flow's first packet was last seen to hit the expert's untracked window.
_untracked_window_seen_ns: Optional[int] = None


def stay_clear_of_untracked_window() -> None:
    if _untracked_window_seen_ns is None:
        return
    margin = 2 * UNTRACKED_WINDOW_NS
    into_period = (time.monotonic_ns() - _untracked_window_seen_ns) % CLOCK_PERIOD_NS
    if into_period < margin:
        time.sleep((margin - into_period) / 1e9)
    elif into_period > CLOCK_PERIOD_NS - margin:
        time.sleep((CLOCK_PERIOD_NS + margin - into_period) / 1e9)


def send_flow(ports: Ports, port: int, shape: Shape) -> tuple[list[Packet], list[int], list[int]]:
    stay_clear_of_untracked_window()
    flow = build_flow()
    pkts, sent_ns, classes = [], [], []
    for i in range(shape.packets):
        if i and shape.pace:
            time.sleep(max(0, sent_ns[-1] / 1e9 + shape.pace - time.monotonic()))
        pkts.append(packet(flow, shape, i))
        sent_ns.append(time.monotonic_ns())
        classes.append(classify(ports, port, pkts[-1]))
    return pkts, sent_ns, classes


def check_flow(ports: Ports, port: int, reference: Reference, shape: Shape) -> list[int]:
    pkts, sent_ns, classes = send_flow(ports, port, shape)
    expected = expected_classes(reference, shape, pkts, sent_ns)

    if classes not in expected and is_hand_written():
        # The first packet may have hit the window in which the expert tracks no new flow. Try once
        # more, with a new flow, and keep every later flow away from that window.
        global _untracked_window_seen_ns
        _untracked_window_seen_ns = sent_ns[0]
        print(f"    {shape.name}: got {as_string(classes[:64])}, trying once more away from the expert's untracked window")
        pkts, sent_ns, classes = send_flow(ports, port, shape)
        expected = expected_classes(reference, shape, pkts, sent_ns)

    if classes not in expected:
        at = next(i for i in range(len(classes)) if classes[i] != expected[0][i])
        raise TestFailure(
            f"{shape.name}: packet {at + 1} left with class {classes[at]}, expected {expected[0][at]}\n  got      {as_string(classes)}\n  expected {as_string(expected[0])}"
        )
    if classes != expected[0]:
        print(f"    {shape.name}: the expert did not see the first gap")

    if len(classes) <= 64:
        print(f"    {shape.name}: {as_string(classes)}")
    return classes


def test(ports: Ports) -> None:
    reference = Reference()
    port = nf_ports()[2]

    step("non-IPv4 frames are dropped")
    ports.send(port, build_non_ip_packet())
    expect_no_packet(ports)

    step("flows the size model calls short are never tracked: each packet gets its own class")
    untracked = [
        Shape("udp, small packets of three sizes", "udp", (36, 72, 100), packets=12),
        Shape("udp, larger packets of three sizes", "udp", (200, 400, 1000), packets=12),
    ]
    for shape in untracked:
        classes = check_flow(ports, port, reference, shape)
        per_packet = classes[: len(shape.payloads)]
        if classes != per_packet * (shape.packets // len(shape.payloads)) or len(set(per_packet)) == 1:
            raise TestFailure(f"{shape.name}: the scenario was meant to show one class per packet size, got {as_string(classes)}")

    step("tracked flows are classified again at their 2nd, 4th, 8th and 32nd packet, on several ports")
    tracked = [
        Shape("tcp, no payload, 300 ms apart", "tcp", (0,), pace=0.3),
        Shape("tcp, 100 B, 100 ms apart", "tcp", (100,), pace=0.1),
        Shape("tcp, 600 B", "tcp", (600,)),
        Shape("tcp, acks and full segments", "tcp", (0, 1400)),
        Shape("tcp, six sizes, 20 ms apart", "tcp", (7, 33, 250, 900, 1460, 20), pace=0.02),
        Shape("tcp, six sizes, 20 ms apart, both directions", "tcp", (7, 33, 250, 900, 1460, 20), pace=0.02, both_ways=True),
        Shape("udp, 1472 B, 150 ms apart", "udp", (1472,), pace=0.15),
        Shape("udp, 548 B, both directions", "udp", (548,), both_ways=True),
    ]
    changed_at = set()
    for i, shape in enumerate(tracked):
        classes = check_flow(ports, nf_ports()[(2 + 9 * i) % len(nf_ports())], reference, shape)
        changed_at |= {n + 1 for n in range(1, len(classes)) if classes[n] != classes[n - 1]}
    if not changed_at or not changed_at <= set(INFERENCE_POINTS):
        raise TestFailure(f"classes changed at packets {sorted(changed_at)}, which must be some of {INFERENCE_POINTS}")

    step("a flow is tracked from its first packet that looks like a long flow's")
    late = Shape("udp, 3 small packets then 548 B", "udp", (36, 72, 100) + (548,) * 37)
    classes = check_flow(ports, port, reference, late)
    if classes[3] == classes[4] == classes[5] == classes[6]:
        raise TestFailure(f"{late.name}: the scenario was meant to change class after tracking began, got {as_string(classes)}")

    step("the gap between packets is one of the statistics")
    # The reference classifies these packets one way with gaps under 128 ms and another above. The
    # paces leave room on both sides for gaps half or twice as long, and for a switch that takes
    # tens of milliseconds to answer each packet.
    sizes = (100, 20, 600)
    fast = check_flow(ports, port, reference, Shape("tcp, three sizes, 20 ms apart", "tcp", sizes, packets=9, pace=0.02))
    slow = check_flow(ports, port, reference, Shape("tcp, three sizes, 300 ms apart", "tcp", sizes, packets=9, pace=0.3))
    if fast == slow:
        raise TestFailure("the scenario was meant to give different classes at the two paces")

    step("the class at the 2048th packet is final")
    final = Shape("tcp, two 600 B segments and an ack", "tcp", (600, 600, 0), packets=2048 + 16)
    classes = check_flow(ports, port, reference, final)
    print(f"    {final.name}: class at packets 1, {', '.join(map(str, INFERENCE_POINTS))}: {as_string([classes[0]] + [classes[n - 1] for n in INFERENCE_POINTS])}")
    if classes[2047] <= DETERMINED or set(classes[2047:]) != {classes[2047]}:
        raise TestFailure(f"{final.name}: from packet 2048 on every packet must carry the same final class, got {as_string(classes[2040:])}")


if __name__ == "__main__":
    run(test, controller_args=CONTROLLER_ARGS)
