#!/usr/bin/env python3
# Brings the toy up on the model, sends one UDP packet (the write: count = 1) and then TCP packets
# of the same address pair (each reads and adds), and prints the TTL each one leaves with:
# 0xa1 when the read returned 1, 0xa3 for 3, else the count's low byte.
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
import testbed  # noqa: E402
from scapy.all import IP, TCP, UDP, Ether  # noqa: E402
from util import Ports  # noqa: E402

p4 = Path(sys.argv[1]).resolve()
ctl = Path(__file__).resolve().parent / "ctl.py"
testbed.require_root()
testbed.up(p4, ctl)
ports = Ports(ports=[1], verbose=False)
try:
    ttls = []
    for proto in ["udp"] + ["tcp"] * 6:
        l4 = UDP(sport=1000, dport=2000) if proto == "udp" else TCP(sport=1000, dport=2000)
        ports.send(1, Ether(dst="02:00:00:aa:bb:cc", src="02:00:00:dd:ee:ff") / IP(src="10.0.0.1", dst="10.0.0.2", ttl=64) / l4)
        got = ports.collect()
        ttls.append(f"{proto}:{got[0].pkt[IP].ttl:#x}" if got else f"{proto}:none")
    print("TTLs:", " ".join(ttls))
    print("expected: udp:0xee tcp:0xa1 tcp:0x2 tcp:0xa3 tcp:0x4 tcp:0x5 tcp:0x6")
finally:
    ports.close()
    testbed.down()
