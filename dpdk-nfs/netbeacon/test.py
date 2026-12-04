#!/usr/bin/python3

"""Drives the traffic classifier one packet at a time and checks the class every packet leaves with.

The NF sends every IPv4 TCP/UDP packet back with its class in the TTL. The flows sent and the
classes expected are those of tests/netbeacon.py, the test the switch programs are held to: its
reference says what class each packet of a flow must get.

The NF runs on one end of a veth pair through DPDK's af_packet PMD and the packets go into the
other end, where the answers come back. --no-pci keeps DPDK away from everything else on the
machine.

Run it as ./test.py with paths.sh already sourced; it re-runs itself under `sudo -E` because raw
sockets, `ip link` and DPDK all need root. The build is dropped back to the invoking user.
"""

import os
import subprocess
import sys
import time

from pathlib import Path
from select import select
from socket import AF_PACKET, SOCK_RAW, htons, socket

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR.parent.parent / "tests"))

NF_IF = "nbnf"
GEN_IF = "nbgen"
LOG = SCRIPT_DIR / "netbeacon.log"

ETH_P_ALL = 3
PACKET_OUTGOING = 4
ANSWER_TIMEOUT_S = 2.0
NO_ANSWER_TIMEOUT_S = 0.7


def run(cmd, **kwargs):
    return subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **kwargs)


def build():
    prefix = ["sudo", "-E", "-u", os.environ["SUDO_USER"]] if os.environ.get("SUDO_USER") else []
    run(prefix + ["make", "-C", str(SCRIPT_DIR)])


def veth_up():
    subprocess.run(["ip", "link", "del", NF_IF], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    run(["ip", "link", "add", NF_IF, "type", "veth", "peer", "name", GEN_IF])
    for iface in (NF_IF, GEN_IF):
        run(["ip", "link", "set", iface, "up"])
        # No address and no IPv6, so the only traffic the NF sees is what this script sends.
        run(["sysctl", "-qw", f"net.ipv6.conf.{iface}.disable_ipv6=1"])


def veth_down():
    subprocess.run(["ip", "link", "del", NF_IF], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def nf_args():
    """The NF's own arguments, as its Makefile gives them (what follows the DPDK ones)."""
    out = subprocess.run(["make", "-s", "-C", str(SCRIPT_DIR), "--eval", "print-args: ; @echo $(NF_ARGS)", "print-args"], check=True, capture_output=True, text=True)
    args = out.stdout.split()
    return args[args.index("--") + 1 :]


def start_nf():
    args = [str(SCRIPT_DIR / "build/nf"), "--no-pci", "--vdev", f"net_af_packet0,iface={NF_IF}", "--lcores", "0", "--no-huge", "--no-shconf", "--"]
    log = open(LOG, "w")
    # The model files are named relative to the NF's directory.
    nf = subprocess.Popen(args + nf_args(), stdout=log, stderr=subprocess.STDOUT, cwd=SCRIPT_DIR)

    for _ in range(30):
        if "forwarding packets" in LOG.read_text():
            return nf
        if nf.poll() is not None:
            break
        time.sleep(1)

    nf.kill()
    print("\nFAIL: the NF did not come up. Its output:\n")
    print("".join(f"  {line}" for line in LOG.read_text().splitlines(keepends=True)))
    raise SystemExit(1)


def main():
    if os.geteuid() != 0:
        os.execvp("sudo", ["sudo", "-E", sys.executable, str(Path(__file__).resolve()), *sys.argv[1:]])

    if subprocess.run(["pkg-config", "--exists", "libdpdk"]).returncode != 0:
        raise SystemExit("pkg-config cannot find libdpdk: source paths.sh before running this")

    sys.argv = sys.argv[:1]
    import netbeacon as switch_test
    from scapy.all import IP, Ether

    class Wire:
        """Stands in for the switch test's ports: one wire, to the NF and back."""

        def __init__(self):
            self.socket = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL))
            self.socket.bind((GEN_IF, 0))

        def send(self, _port, pkt):
            self.socket.send(bytes(pkt))

        def answer(self, timeout):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                ready, _, _ = select([self.socket], [], [], deadline - time.monotonic())
                if not ready:
                    break
                data, addr = self.socket.recvfrom(65535)
                if addr[2] != PACKET_OUTGOING:
                    return Ether(data)
            return None

    def classify(wire, port, pkt):
        wire.send(port, pkt)
        got = wire.answer(ANSWER_TIMEOUT_S)
        if got is None or IP not in got:
            raise switch_test.TestFailure(f"no answer to {pkt.summary()}")
        expected = pkt.copy()
        expected[IP].ttl = got[IP].ttl
        switch_test.assert_equal_packets(Ether(bytes(expected)), got, [switch_test.HeaderField.IP_CHECKSUM])
        return got[IP].ttl

    def expect_no_packet(wire):
        got = wire.answer(NO_ANSWER_TIMEOUT_S)
        if got is not None:
            raise switch_test.TestFailure(f"expected no packet, got {got.summary()}")

    build()
    veth_up()
    nf = None
    try:
        nf = start_nf()
        # The switch test, with this wire in place of the switch's ports and none of its allowances for a hand-written program.
        switch_test.classify = classify
        switch_test.expect_no_packet = expect_no_packet
        switch_test.is_hand_written = lambda: False
        switch_test.nf_ports = lambda: [0] * 32
        switch_test.test(Wire())
        print("\nnetbeacon (DPDK): PASSED")
    except switch_test.TestFailure as e:
        print(f"\n*** TEST FAILED ***\n{e}")
        raise SystemExit(1)
    finally:
        if nf is not None:
            nf.terminate()
        veth_down()


if __name__ == "__main__":
    main()
