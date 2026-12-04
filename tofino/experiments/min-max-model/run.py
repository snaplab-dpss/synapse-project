#!/usr/bin/env python3
# Brings the toy up on the model and sends the same pair of ports in both orders; prints the min
# (IPv4 identification) and max (IPv4 checksum) each packet leaves with.
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
import testbed  # noqa: E402
from scapy.all import IP, TCP, Ether  # noqa: E402
from util import Ports  # noqa: E402

p4 = Path(sys.argv[1]).resolve()
testbed.require_root()
testbed.up(p4, Path(__file__).resolve().parent / "ctl.py")
ports = Ports(ports=[1], verbose=False)
try:
    for sport, dport in [(0x0B93, 0xCA28), (0xCA28, 0x0B93), (0x1234, 0x0042), (0x0042, 0x1234)]:
        ports.send(1, Ether() / IP(src="10.0.0.1", dst="10.0.0.2") / TCP(sport=sport, dport=dport))
        got = ports.collect()
        ip = got[0].pkt[IP] if got else None
        print(f"ports {sport:#06x} {dport:#06x}: min {ip.id:#06x} max {ip.chksum:#06x}" if ip else "no packet")
finally:
    ports.close()
    testbed.down()
