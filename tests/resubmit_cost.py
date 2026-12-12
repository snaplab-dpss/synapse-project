#!/usr/bin/env python3
"""Model test for tofino/experiments/resubmit-cost: every packet comes back unchanged on its own
port, after one pass in the forward and mirror modes and after two in every resubmit mode, and the
mirror modes send one copy per packet to the mirror port's egress.

Run as root inside an SDE container: brings the model up, tests, and tears it down.
"""

import subprocess
import sys
import time

from pathlib import Path

import testbed

from util import Ports, build_packet, step

REPO = Path(__file__).resolve().parent.parent
P4 = REPO / "tofino" / "experiments" / "resubmit-cost" / "resubmit-cost.p4"
CONTROLLER = REPO / "tofino" / "experiments" / "resubmit-cost" / "resubmit-cost.py"

# One port in each of the four pipes.
FRONT_PANEL_PORTS = [1, 9, 17, 25]
PACKETS_PER_PORT = 50

# Where the mirror modes send their copies: no test port.
MIRROR_PORT = 2

CONTROLLER_ATTEMPTS = 6


def controller(*args: str) -> str:
    env = testbed.sde_env()
    env["PYTHONPATH"] = testbed.sde_python_path(env)
    # bfrt's gRPC server comes up a little after switchd reports itself started.
    for attempt in range(1, CONTROLLER_ATTEMPTS + 1):
        proc = subprocess.run([str(CONTROLLER), *args], cwd=CONTROLLER.parent, env=env, capture_output=True, text=True)
        if proc.returncode == 0:
            return proc.stdout
        if attempt < CONTROLLER_ATTEMPTS:
            time.sleep(5)
    raise testbed.TestbedError(f"{CONTROLLER.name} {' '.join(args)} failed:\n{proc.stdout}{proc.stderr}")


def passes() -> dict[int, int]:
    return {nth: packets for nth, packets in (map(int, line.split(":")) for line in controller("passes").splitlines())}


def run_mode(ports: Ports, mode: str) -> None:
    step(f"mode {mode}: {PACKETS_PER_PORT} packets into each of ports {FRONT_PANEL_PORTS}")
    controller("mode", mode)

    sent: dict[int, list[bytes]] = {p: [] for p in FRONT_PANEL_PORTS}
    for _ in range(PACKETS_PER_PORT):
        for port in FRONT_PANEL_PORTS:
            pkt = build_packet()
            sent[port].append(bytes(pkt))
            ports.send(port, pkt)
    received = ports.collect(timeout=10, settle=2)

    got: dict[int, list[bytes]] = {p: [] for p in FRONT_PANEL_PORTS}
    for r in received:
        got.setdefault(r.port, []).append(r.raw)
    for port in FRONT_PANEL_PORTS:
        if sorted(got[port]) != sorted(sent[port]):
            raise AssertionError(f"port {port}: sent {len(sent[port])} packets, {len(got[port])} came back, or their bytes differ")

    total = PACKETS_PER_PORT * len(FRONT_PANEL_PORTS)
    expected = {1: total, 2: total if mode.startswith("resubmit") else 0}
    counted = passes()
    if counted != expected:
        raise AssertionError(f"packets per pass: expected {expected}, got {counted}")
    expected_mirrored = total if "mirror" in mode else 0
    mirrored = int(controller("mirrored").strip().split(":")[1])
    if mirrored != expected_mirrored:
        raise AssertionError(f"mirrored copies: expected {expected_mirrored}, got {mirrored}")
    print(f"  every packet back unchanged on its own port; packets per pass {counted}; {mirrored} mirrored")


def main() -> int:
    testbed.require_root()
    testbed.ensure_veths()
    nf = P4.stem
    testbed.build(P4, CONTROLLER)
    testbed.down()
    try:
        testbed.start_model(nf)
        testbed.start_switchd(nf)
        routes = [a for p in FRONT_PANEL_PORTS for a in ("--route", str(p), str(p))]
        print(controller("setup", "--enable", *map(str, FRONT_PANEL_PORTS), *routes), end="")
        print(controller("ports", *map(str, FRONT_PANEL_PORTS)), end="")
        print(controller("mirror-to", str(MIRROR_PORT)), end="")
        ports = Ports(FRONT_PANEL_PORTS, verbose=False)
        for mode in ("forward", "mirror", "resubmit", "resubmit-mirror", "resubmit-data", "forward"):
            run_mode(ports, mode)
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
