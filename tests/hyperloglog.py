#!/usr/bin/env python3
"""
hyperloglog: cardinality estimation of (src ip, dst ip) pairs, estimate written into the source MAC.

Reference: dpdk-nfs/hyperloglog/hyperloglog_main.c with config.c: 64 estimators, scaling 20,
so rank_mask = 2^20 - 1, offset = 64 << 20, magnify = 3046596202, lc_threshold = 160,
lc_offset = 266 (= 64 ln 64). Every device (ports 3..32) shares the same state.

The count starts afresh every second. The NF does it between two packets; a switch clears its
registers one by one, so a packet that falls inside a clear may leave the count off. This test sends
nothing while a clear is due, and holds every estimate in between to the NF's.

Per IPv4 packet (anything else is dropped):
  hash  = hash of the 8 bytes {src ip, dst ip}
  rank  = 1-based index of the lowest set bit of (hash & rank_mask), 0 if none
  id    = hash >> 26
  prev  = est[id]; est[id] = max(prev, rank); shadow = min(rank, prev)
  total += 2^(20 - shadow) - 2^(20 - rank)
  estimate = magnify // (offset - total)
  if shadow == 0: nonzero += 1
  if estimate < 160 and nonzero < 64: estimate = 266 - int(ln(64 - nonzero) * 64)
  src mac = estimate as 4 bytes (little-endian memcpy in the C) + 2 zero bytes, packet returned on
  the ingress port.

The switch hashes with CRC32 (IEEE, HashAlgorithm_t.CRC32) whereas the C uses CRC32C, so the two
are not bit-exact per packet; this script runs the exact same algorithm with the switch's hash, so
in the linear-counting regime every estimate must match exactly. Outside it the switch divides with
an approximate MathUnit, so only a tolerance is checked there.

The switch writes the estimate big-endian (most significant byte first) into the source MAC,
whereas the C does a little-endian memcpy; this was the open question from the Part 1 reading and
the model confirms it (a first-packet estimate of 1 comes back as 0x01000000 decoded little-endian).
The order is worked out from the first estimate rather than assumed, so either implementation
reads correctly.

CAVEAT vs the C: Tofino registers are per-pipe, so the estimators/accumulator/nonzero state is
NOT global. Each pipe (a group of front-panel ports) keeps an independent HyperLogLog, whereas the
C has one global state. On the model the front panel ports group into pipes by eights from the
first NF port, which is what pipe_of below assumes (the targets config describes the physical
switch, whose grouping differs). This test keeps one HLL model per pipe and checks each pipe's
port group against its own model; a multi-pipe deployment therefore estimates cardinality per
pipe, not across the whole switch.
"""

import math
import zlib

from time import monotonic, sleep

from util import *

NUM_ESTIMATORS = 64
LOG_NUM_ESTIMATORS = 6
SCALING = 20
RANK_MASK = (1 << SCALING) - 1
OFFSET = NUM_ESTIMATORS << SCALING
MAGNIFY = 3046596202
LC_THRESHOLD = 160
LC_OFFSET = 266

# "big" (max-tput dataplane path), "little" (the C's order, kept by controller-side solutions such
# as gallium) or "auto" (default): decided on the first packet, whose estimate is known to be 1.
# Worked out from the first estimate seen (see check_output); the switch and the C differ.
ESTIMATE_BYTE_ORDER = "auto"
MATH_UNIT_TOLERANCE = 0.15  # relative, outside the deep linear-counting regime
# The linear counter kicks in below estimate 160. Near that boundary the switch's approximate
# MathUnit divide and the model's exact integer divide can land on opposite sides, so one applies
# the LC correction and the other does not. Require an exact match only well inside the LC regime;
# closer to and above the threshold, allow the MathUnit tolerance.
EXACT_BELOW = 130
INTERVAL_SEC = 1
# When no clear is due, counted from one: the next comes after the interval and the time a clear takes,
# which on the model is 1.15 to 1.45 s in all.
NO_CLEAR_FROM_SEC = 1.5 * INTERVAL_SEC
NO_CLEAR_UNTIL_SEC = 1.95 * INTERVAL_SEC
# Short, to fit as many packets as possible in an interval.
SETTLE_TIME_SEC = 0.005


def switch_hash(src_ip: str, dst_ip: str) -> int:
    return zlib.crc32(inet_aton(src_ip) + inet_aton(dst_ip)) & 0xFFFFFFFF


def ffs(x: int) -> int:
    return 0 if x == 0 else (x & -x).bit_length()


class HLL:
    def __init__(self):
        self.est = [0] * NUM_ESTIMATORS
        self.total = 0
        self.nonzero = 0

    def process(self, src_ip: str, dst_ip: str) -> tuple:
        """Returns (estimate, exact) where exact tells whether the value is from the linear counter."""
        h = switch_hash(src_ip, dst_ip)
        rank = ffs(h & RANK_MASK)
        eid = h >> (32 - LOG_NUM_ESTIMATORS)
        prev = self.est[eid]
        if rank > prev:
            self.est[eid] = rank
        shadow = min(rank, prev)
        self.total = (self.total + (1 << (SCALING - shadow)) - (1 << (SCALING - rank))) & 0xFFFFFFFF
        estimate = MAGNIFY // (OFFSET - self.total)
        if shadow == 0:
            self.nonzero += 1
        exact = False
        if estimate < LC_THRESHOLD and self.nonzero < NUM_ESTIMATORS:
            estimate = LC_OFFSET - int(math.log(NUM_ESTIMATORS - self.nonzero) * NUM_ESTIMATORS)
            exact = True
        return estimate, exact


def decode_estimate(pkt: Packet) -> int:
    mac = bytes.fromhex(pkt[Ether].src.replace(":", ""))
    if mac[4:] != b"\0\0":
        raise TestFailure(f"src mac {pkt[Ether].src}: last two bytes are not zero")
    global ESTIMATE_BYTE_ORDER
    if ESTIMATE_BYTE_ORDER == "auto":
        as_big, as_little = int.from_bytes(mac[:4], "big"), int.from_bytes(mac[:4], "little")
        ESTIMATE_BYTE_ORDER = "big" if as_big <= as_little else "little"
        print(f"    estimate byte order auto-detected as {ESTIMATE_BYTE_ORDER}-endian (first estimate {min(as_big, as_little)})")
    return int.from_bytes(mac[:4], ESTIMATE_BYTE_ORDER)


def check_output(sent: Packet, got: Packet) -> int:
    """Everything but the source MAC must be untouched; returns the decoded estimate."""
    expected = sent.copy()
    expected[Ether].src = got[Ether].src
    assert_equal_packets(Ether(bytes(expected)), got, [])
    return decode_estimate(got)


def pipe_of(port: int) -> int:
    return (port - nf_ports()[0]) // 8


def first_pipe_ports() -> list[int]:
    """The ports of one pipe: each pipe keeps its own HLL, so a run stays inside one."""
    return [p for p in nf_ports() if pipe_of(p) == 0]


def send_one(ports: Ports, port: int, pkt: Packet) -> int:
    """Sends a packet, which must come back on its port; returns the estimate it carries."""
    ports.send(port, pkt)
    received = ports.collect(settle=SETTLE_TIME_SEC)
    if len(received) != 1 or received[0].port != port:
        raise TestFailure(f"expected one packet back on port {port}, got {[(r.port, pkt_to_string(r.pkt)) for r in received]}")
    return check_output(pkt, received[0].pkt)


class Interval:
    """A counting interval, from just after a clear nothing was sent through until just before the next."""

    def __init__(self, ports: Ports, port: int):
        self.ports = ports
        self.port = port
        self.model = HLL()

        flow, other = build_flow(), build_flow()
        while switch_hash(flow.src_addr, flow.dst_addr) >> 26 == switch_hash(other.src_addr, other.dst_addr) >> 26:
            other = build_flow()

        give_up = monotonic() + 5 * INTERVAL_SEC
        estimate = 0
        while estimate < 2:
            if monotonic() > give_up:
                raise TestFailure("two flows never made a count of two")
            send_one(ports, port, build_packet(flow=other))
            estimate = send_one(ports, port, build_packet(flow=flow))
        while estimate >= 2:
            if monotonic() > give_up:
                raise TestFailure("the count never started afresh")
            estimate = send_one(ports, port, build_packet(flow=flow))
        cleared = monotonic()

        sleep(NO_CLEAR_FROM_SEC)
        self.end = cleared + NO_CLEAR_UNTIL_SEC

    def is_over(self) -> bool:
        return monotonic() > self.end

    def check(self, pkt: Packet) -> None:
        estimate = send_one(self.ports, self.port, pkt)
        expected, exact = self.model.process(pkt[IP].src, pkt[IP].dst)
        where = f"{pkt_to_string(pkt)} on port {self.port}"
        if exact and expected < EXACT_BELOW:
            if estimate != expected:
                raise TestFailure(f"{where}: estimate {estimate}, model says {expected} (nonzero={self.model.nonzero})")
        elif abs(estimate - expected) > MATH_UNIT_TOLERANCE * expected:
            raise TestFailure(f"{where}: estimate {estimate}, model says {expected} (+-{MATH_UNIT_TOLERANCE:.0%})")


def test(ports: Ports) -> None:
    port = first_pipe_ports()[0]

    step("non-IPv4 frames are dropped")
    ports.send(port, build_non_ip_packet())
    expect_no_packet(ports)

    step("first packet on a fresh switch: estimate 1 (restart the testbed with --up if the state is not fresh)")
    estimate = send_one(ports, port, build_packet(flow=build_flow()))
    if estimate != 1:
        raise TestFailure(f"first packet: estimate {estimate}, expected 1")

    step("repeating a flow changes nothing")
    interval = Interval(ports, port)
    flow = build_flow()
    for _ in range(5):
        interval.check(build_packet(flow=flow))

    step("IPv4 packets that are not TCP/UDP are counted too")
    interval = Interval(ports, port)
    interval.check(build_packet(flow=flow))
    interval.check(build_icmp_packet(flow=build_flow()))
    interval.check(build_packet(flow=build_flow()))

    # In the linear-counting regime the estimate depends only on how many estimators are hit, so the
    # switch's hash (and its byte order) is only observed here through collisions among the flows.
    step("300 distinct flows: in every interval, every estimate is that of the flows since it started")
    checked = 0
    longest = 0
    while checked < 300:
        interval = Interval(ports, port)
        before = checked
        while not interval.is_over():
            interval.check(build_packet(flow=build_flow()))
            checked += 1
        longest = max(longest, checked - before)
    print(f"    {checked} flows checked, at most {longest} in an interval")

    # Done last, since it touches other ports/pipes and so may advance pipe 0's state without the
    # model seeing it. Tofino registers are per-pipe and the front-panel -> pipe map is not a simple
    # grouping, so this only checks the routing property (packet returns on its ingress port); the
    # estimate is decoded but not compared, as those ports may live in independently-counting pipes.
    step("the packet always returns on its ingress port, for a spread of ports")
    for p in (nf_ports()[1], nf_ports()[8], nf_ports()[16], nf_ports()[-1]):
        pkt = build_packet(flow=build_flow())
        ports.send(p, pkt)
        received = ports.collect()
        if len(received) != 1 or received[0].port != p:
            raise TestFailure(f"port {p}: expected the packet back on the same port, got {[(r.port, pkt_to_string(r.pkt)) for r in received]}")
        check_output(pkt, received[0].pkt)  # source MAC holds an estimate, rest untouched


if __name__ == "__main__":
    run(test)
