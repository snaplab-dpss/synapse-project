#!/usr/bin/env python3
"""The recirculation performance model of the paper's appendix ("Tofino Performance Prediction"),
the one synapse's PerfOracle implements: the output of one pipe's recirculation port.

Every packet is recirculated once; a fraction s[0] of those goes around a second time, a fraction
s[1] of those a third time, and so on. When the recirculation port is saturated every packet in it
is equally likely to be dropped, which makes the surplus traffic T_s[i] the root of a polynomial
in T_s[0] (solved with Newton's method).
"""

import math


def surplus_rates(tin: float, s: list[float], c_r: float) -> list[float]:
    """T_s[i], the rate recirculated an (i + 2)-th time, on a saturated recirculation port."""
    s0 = s[0]

    def scale(i: int) -> float:
        # T_s[i] = T_s[0]^(i+1) * scale(i)
        return math.prod(s[1 : i + 1]) / (tin * s0) ** i

    def f(x: float) -> float:
        return -tin * c_r * s0 + x * tin + x**2 + sum(x ** (i + 2) * scale(i) for i in range(1, len(s)))

    def df(x: float) -> float:
        return tin + 2 * x + sum((i + 2) * x ** (i + 1) * scale(i) for i in range(1, len(s)))

    # f is increasing and convex on x >= 0 with f(0) < 0, so Newton converges from any start.
    x = c_r / 2
    for _ in range(100):
        step = f(x) / df(x)
        x -= step
        if abs(step) < 1e-12 * c_r:
            break
    else:
        raise RuntimeError(f"Newton did not converge for tin={tin} s={s}")

    return [x ** (i + 1) * scale(i) for i in range(len(s))]


def tout(tin: float, s: list[float], c_r: float, c_p: float) -> float:
    """Output rate of a pipe whose traffic tin all goes through its recirculation port once, with
    recirculation surplus s = [s0, s1, ...] on top, and leaves through one port of capacity c_p."""
    if tin == 0:
        return 0.0

    # Nothing goes around again after a level that recirculates nothing.
    s = list(s[: s.index(0)] if 0 in s else s)

    load = tin * sum(math.prod(s[:i]) for i in range(len(s) + 1))
    if load <= c_r:
        return min(tin, c_p)

    if not s:
        return min(tin, c_p, c_r)

    ts = surplus_rates(tin, s, c_r)
    total = tin + sum(ts)
    leaving_after = [tin * (1 - s[0])] + [ts[i] * (1 - (s[i + 1] if i + 1 < len(s) else 0)) for i in range(len(s))]
    return min(tin, c_p, sum(leaving_after) / total * c_r)


if __name__ == "__main__":
    checks = [
        (200, [1.0], 38),
        (100, [0.4], 88),
        (75, [0.7], 73),
        (100, [0.5, 0.0], 81.5),
        (200, [0.5, 1.0], 57),
        (100, [0.5, 1.0], 59),
    ]
    for tin, s, expected in checks:
        print(f"tin={tin} s={s}: {tout(tin, s, 125, 100):6.2f} (paper ~{expected})")
