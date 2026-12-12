#!/usr/bin/env python3
"""Model test for tofino/testbed/recirc-model: every packet comes out of its output port, and the switch
recirculates exactly the fractions it is told to.

Run as root inside an SDE container: brings the model up, tests, and tears it down.
"""

import subprocess
import sys
import time

from pathlib import Path

import testbed

from util import Ports, build_packet, step

REPO = Path(__file__).resolve().parent.parent
P4 = REPO / "tofino" / "testbed" / "recirc-model" / "recirc-model.p4"
CONTROLLER = REPO / "tofino" / "testbed" / "recirc-model" / "recirc-model.py"

FRONT_PANEL_PORTS = list(range(1, 33))

# A multiple of the counters' period (20) and of every level's share of it, so each fraction is
# drawn a whole number of periods and the departure counts are exact.
PACKETS_PER_CASE = 400

# (s0, s1)
CASES = [
    (0.0, 0.0),
    (0.1, 0.0),
    (0.5, 0.5),
    (0.25, 0.75),
    (0.75, 0.1),
    (1.0, 1.0),
]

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


def ports_per_pipe() -> dict[int, tuple[int, int]]:
    """Two input ports in each pipe."""
    by_pipe: dict[int, list[int]] = {}
    for line in controller("ports", *map(str, FRONT_PANEL_PORTS)).splitlines():
        front_panel_port, _, pipe = map(int, line.split(":"))
        by_pipe.setdefault(pipe, []).append(front_panel_port)
    if any(len(ports) < 2 for ports in by_pipe.values()):
        raise testbed.TestbedError(f"a pipe holds fewer than 2 front-panel ports: {by_pipe}")
    return {pipe: (ports[0], ports[1]) for pipe, ports in sorted(by_pipe.items())}


def route_onto_first(in_a: int, in_b: int, recirc_pipe: int) -> None:
    """Both inputs onto the first one's transmit side, as the model sweep routes them; the
    recirculation port must be the first input's pipe's."""
    out = controller("setup", "--route", str(in_a), str(in_a), "--route", str(in_b), str(in_a))
    print(out, end="")
    if f"(pipe {recirc_pipe})" not in out:
        raise AssertionError(f"expected the recirculation port of pipe {recirc_pipe}:\n{out}")


def departures() -> dict[int, int]:
    return {trips: packets for trips, packets in (map(int, line.split(":")) for line in controller("departures").splitlines())}


def run_case(ports: Ports, in_a: int, in_b: int, out: int, s0: float, s1: float) -> None:
    step(f"s0={s0} s1={s1}: {PACKETS_PER_CASE} packets from ports {in_a} and {in_b}")
    controller("fractions", "--s0", str(s0), "--s1", str(s1))
    controller("departures", "--clear")

    for i in range(PACKETS_PER_CASE):
        ports.send(in_a if i % 2 == 0 else in_b, build_packet())
    received = ports.collect(timeout=10, settle=2)

    by_port: dict[int, int] = {}
    for r in received:
        by_port[r.port] = by_port.get(r.port, 0) + 1
    if by_port != {out: PACKETS_PER_CASE}:
        raise AssertionError(f"expected {PACKETS_PER_CASE} packets on port {out}, got {by_port}")

    expected = {
        1: round(PACKETS_PER_CASE * (1 - s0)),
        2: round(PACKETS_PER_CASE * s0 * (1 - s1)),
        3: round(PACKETS_PER_CASE * s0 * s1),
    }
    got = departures()
    if got != expected:
        raise AssertionError(f"departures by trips: expected {expected}, got {got}")
    print(f"  departures by trips {got}")


def run_own_outputs(ports: Ports, routes: list[tuple[int, int]]) -> None:
    """Each input back onto its own port, as the recirculation capacity measurement routes them."""
    step(f"routes {routes}: {PACKETS_PER_CASE} packets, s0=0.5 s1=0.5")
    controller("setup", *[a for i, o in routes for a in ("--route", str(i), str(o))])
    controller("fractions", "--s0", "0.5", "--s1", "0.5")

    for i in range(PACKETS_PER_CASE):
        ports.send(routes[i % len(routes)][0], build_packet())
    received = ports.collect(timeout=10, settle=2)

    by_port: dict[int, int] = {}
    for r in received:
        by_port[r.port] = by_port.get(r.port, 0) + 1
    expected = {o: PACKETS_PER_CASE // len(routes) for _, o in routes}
    if by_port != expected:
        raise AssertionError(f"expected {expected} packets per output port, got {by_port}")
    print(f"  received per output port {by_port}")


def main() -> int:
    testbed.require_root()
    testbed.ensure_veths()
    nf = P4.stem
    testbed.build(P4, CONTROLLER)
    testbed.down()
    try:
        testbed.start_model(nf)
        testbed.start_switchd(nf)
        print(controller("setup", "--enable", *map(str, FRONT_PANEL_PORTS)), end="")
        by_pipe = ports_per_pipe()
        for pipe, (in_a, in_b) in by_pipe.items():
            step(f"pipe {pipe}: inputs {in_a} and {in_b}, output {in_a}")
            route_onto_first(in_a, in_b, pipe)
            ports = Ports([in_a, in_b], verbose=False)
            for s0, s1 in CASES:
                run_case(ports, in_a, in_b, in_a, s0, s1)
            run_own_outputs(ports, [(in_a, in_a), (in_b, in_b)])
            ports.close()

        # Inputs in two pipes: the second's packets cross to the first's recirculation port.
        (pipe_a, (in_a, _)), (_, (in_b, _)) = list(by_pipe.items())[:2]
        step(f"pipes {pipe_a} and {list(by_pipe)[1]}: inputs {in_a} and {in_b}, output {in_a}")
        route_onto_first(in_a, in_b, pipe_a)
        ports = Ports([in_a, in_b], verbose=False)
        for s0, s1 in CASES:
            run_case(ports, in_a, in_b, in_a, s0, s1)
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
