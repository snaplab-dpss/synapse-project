#!/usr/bin/env python3
"""Runs each variant of predicate-output-position.p4 on the model and checks the predicate and the
entry each packet gets back. Run as root inside an SDE container (sudo -E), from anywhere:

  test.py [VARIANT...]    (default: all)
"""

import os
import struct
import subprocess
import sys
import tempfile
import time

from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "tests"))

import testbed  # noqa: E402

from scapy.all import Ether, Raw  # noqa: E402
from util import Ports, step  # noqa: E402

SOURCE = Path(__file__).resolve().parent / "predicate-output-position.p4"
CONTROLLER = Path(__file__).resolve().parent / "predicate-output-position.py"
VARIANTS = [0, 1, 2, 3, 4]

PORT = 1
SLOT = 5
FLOW_A = 0xAAAA0001
FLOW_B = 0xBBBB0002
UNTOUCHED = 0xFFFFFFFF

# (flow, now) -> (predicate, old owner, old time). The predicate is one-hot over (match, expired):
# 1 neither, 2 match only, 4 expired only, 8 both. TIMEOUT is 100.
PACKETS = [
    ((FLOW_A, 1000), (4, 0, 0)),  # empty entry: expired, A takes it
    ((FLOW_A, 1010), (2, FLOW_A, 1000)),  # A's own: match
    ((FLOW_B, 1020), (1, FLOW_A, 1010)),  # neither: the entry stays A's
    ((FLOW_B, 2000), (4, FLOW_A, 1010)),  # A has gone quiet: B takes it
    ((FLOW_B, 2200), (8, FLOW_B, 2000)),  # B's own and quiet: both
]


def controller(program: str, *args: str) -> str:
    env = testbed.sde_env()
    env["PYTHONPATH"] = testbed.sde_python_path(env)
    for attempt in range(6):
        proc = subprocess.run([str(CONTROLLER), "--program", program, *args], env=env, capture_output=True, text=True)
        if proc.returncode == 0:
            return proc.stdout
        time.sleep(5)
    raise testbed.TestbedError(f"controller {' '.join(args)} failed:\n{proc.stderr[-2000:]}")


def run(variant: int, workdir: Path) -> str:
    program = f"{SOURCE.stem}-v{variant}"
    p4 = workdir / f"{program}.p4"
    p4.write_text(f'#define VARIANT {variant}\n#include "{SOURCE}"\n')
    try:
        testbed.build(p4, CONTROLLER)
        testbed.down()
        testbed.start_model(program)
        testbed.start_switchd(program)
        controller(program, "ports", str(PORT))
        ports = Ports([PORT], verbose=False)
        step(f"variant {variant}")
        for seq, ((flow, now), want) in enumerate(PACKETS):
            if variant == 0:
                want = (want[0], UNTOUCHED, UNTOUCHED)
            values = struct.pack("!HIIHII", SLOT, flow, now, 0xFFFF, UNTOUCHED, UNTOUCHED)
            ports.send(PORT, Ether(dst="02:00:00:00:00:01", src="02:00:00:00:01:00", type=0x88B5) / Raw(values + bytes(32)))
            replies = [r for r in ports.collect(timeout=10, settle=1) if r.port == PORT and r.raw[12:14] == b"\x88\xb5"]
            if not replies:
                return f"FAILED: no reply to packet {seq}"
            _, _, _, outcome, old_owner, old_time = struct.unpack("!HIIHII", replies[0].raw[14:34])
            got = (outcome, old_owner, old_time)
            print(f"  packet {seq}: got {got}, expected {want}")
            if got != want:
                return f"FAILED: packet {seq}: got {got}, expected {want}"
        ports.close()
        return "PASSED"
    except testbed.TestbedError as e:
        return f"FAILED: {e}"
    finally:
        testbed.down()


def main() -> int:
    testbed.require_root()
    testbed.ensure_veths()
    variants = [int(v) for v in sys.argv[1:]] or VARIANTS
    results = {}
    with tempfile.TemporaryDirectory() as workdir:
        # make runs as the invoking user, in the program's directory.
        os.chmod(workdir, 0o777)
        for variant in variants:
            results[variant] = run(variant, Path(workdir))
    for variant, result in results.items():
        print(f"variant {variant}: {result}")
    return 0 if all(r == "PASSED" for r in results.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
