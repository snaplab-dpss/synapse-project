#!/usr/bin/env python3
"""Runs each variant of diff-sign-bit.p4 on the model and checks, for pairs (a, b), whether the
program says a - b is negative (as 32-bit two's complement). Run as root inside an SDE container (sudo -E), from anywhere:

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

SOURCE = Path(__file__).resolve().parent / "diff-sign-bit.p4"
CONTROLLER = Path(__file__).resolve().parent / "diff-sign-bit.py"
VARIANTS = [1, 2, 3, 4]
BOUND = 15258

PORT = 1
# a values around the bound and at the 32-bit extremes; b is BOUND for every variant (variant 2
# reads it from the packet).
VALUES = [0, 1, 305, BOUND - 1, BOUND, BOUND + 1, 0x7FFFFFFF, 0x80000000, 0x80003B9A, 0xFFFFFFFF]


def negative(a: int, b: int) -> int:
    return ((a - b) & 0xFFFFFFFF) >> 31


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
        wrong = []
        for seq, a in enumerate(VALUES):
            values = struct.pack("!IIB", a, BOUND, 0xFF)
            ports.send(PORT, Ether(dst="02:00:00:00:00:01", src="02:00:00:00:01:00", type=0x88B5) / Raw(values + bytes(40)))
            replies = [r for r in ports.collect(timeout=10, settle=1) if r.port == PORT and r.raw[12:14] == b"\x88\xb5"]
            if not replies:
                return f"FAILED: no reply to packet {seq}"
            got = replies[0].raw[22]
            want = negative(BOUND, a) if variant == 4 else negative(a, BOUND)
            print(f"  a {a:#010x}: sign {got}, expected {want}")
            if got != want:
                wrong.append(f"{a:#x}")
        if wrong:
            return f"FAILED: wrong sign for a in {wrong}"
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
