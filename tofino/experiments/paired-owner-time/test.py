#!/usr/bin/env python3
"""Runs paired-owner-time.p4 (variant 5) on the model: does the paired action report and store what
its source says? Run as root inside an SDE container (sudo -E), from anywhere.

Each packet names a slot and a flow, and comes back with whether it matched the slot's owner,
whether the owner had gone quiet, and the slot's packet count.
"""

import struct
import subprocess
import sys
import time

from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "tests"))

import testbed  # noqa: E402

from scapy.all import Ether, Raw  # noqa: E402
from util import Ports, step  # noqa: E402

P4 = Path(__file__).resolve().parent / "paired-owner-time.p4"
CONTROLLER = Path(__file__).resolve().parent / "paired-owner-time.py"

PORT = 1
SLOT = 5
# Same low 15 bits: the other of the two registers that hold the 65536 slots.
HIGH_SLOT = SLOT + 32768
FLOW_A = 0xAAAA0001
FLOW_B = 0xBBBB0002
# Longer than the program's TIMEOUT (about 2 s).
QUIET_SEC = 4
CONTROLLER_ATTEMPTS = 6


def controller(*args: str) -> str:
    env = testbed.sde_env()
    env["PYTHONPATH"] = testbed.sde_python_path(env)
    for attempt in range(1, CONTROLLER_ATTEMPTS + 1):
        proc = subprocess.run([str(CONTROLLER), *args], cwd=CONTROLLER.parent, env=env, capture_output=True, text=True)
        if proc.returncode == 0:
            return proc.stdout
        if attempt < CONTROLLER_ATTEMPTS:
            time.sleep(5)
    raise testbed.TestbedError(f"controller {' '.join(args)} failed:\n{proc.stderr[-2000:]}")


def burst(ports: Ports, what: str, flows: list[int], expected: list[tuple[int, int, int]], slot: int = SLOT) -> None:
    step(what)
    for seq, flow in enumerate(flows):
        values = struct.pack("!HIBBI", slot, flow, 0xFF, 0xFF, 0)
        ports.send(PORT, Ether(dst="02:00:00:00:00:01", src=f"02:00:00:00:01:{seq:02x}", type=0x88B5) / Raw(values + bytes(40)))
    got = {}
    for r in ports.collect(timeout=10, settle=2):
        if r.port == PORT and r.raw[12:14] == b"\x88\xb5":
            _, _, match, expired, count = struct.unpack("!HIBBI", r.raw[14:26])
            got[r.raw[11]] = (match, expired, count)
    for seq, want in enumerate(expected):
        flow = "A" if flows[seq] == FLOW_A else "B"
        print(f"  flow {flow}: (match, expired, count) = {got.get(seq)}, expected {want}")
        if got.get(seq) != want:
            raise AssertionError(f"packet {seq} of '{what}'")


def main() -> int:
    testbed.require_root()
    testbed.ensure_veths()
    nf = P4.stem
    testbed.build(P4, CONTROLLER)
    testbed.down()
    try:
        testbed.start_model(nf)
        testbed.start_switchd(nf)
        print(controller("ports", str(PORT)), end="")
        ports = Ports([PORT], verbose=False)
        burst(ports, "empty slot: A takes it, A again, then B while A holds it", [FLOW_A, FLOW_A, FLOW_B], [(0, 1, 1), (1, 0, 2), (0, 0, 3)])
        burst(ports, "the slot with the same low bits in the other register is still empty: B takes it, then A", [FLOW_B, FLOW_A], [(0, 1, 1), (0, 0, 2)], HIGH_SLOT)
        # Collecting a burst takes longer than the timeout, so A finds its own slot expired.
        burst(ports, "and the first slot is still A's", [FLOW_A, FLOW_B], [(1, 1, 1), (0, 0, 2)])
        time.sleep(QUIET_SEC)
        burst(ports, "the other register's slot: B comes back after a quiet period", [FLOW_B], [(1, 1, 1)], HIGH_SLOT)
        burst(ports, "A has gone quiet: B takes the slot, B again, then A while B holds it", [FLOW_B, FLOW_B, FLOW_A], [(0, 1, 1), (1, 0, 2), (0, 0, 3)])
        time.sleep(QUIET_SEC)
        burst(ports, "B comes back after a quiet period", [FLOW_B], [(1, 1, 1)])
        ports.close()
    except (AssertionError, testbed.TestbedError) as e:
        print(f"FAILED: {e}", file=sys.stderr)
        return 1
    finally:
        testbed.down()

    print("PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
