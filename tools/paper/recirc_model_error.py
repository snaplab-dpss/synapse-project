#!/usr/bin/env python3
"""Error of the recirculation performance model against hardware, over the points the paper plots
(plots/plot_tput_recirc_model.py): the numbers quoted in the appendix "Tofino Performance
Prediction".

Error at a point = |mean measured output - model output|, relative to the model and in Gbps,
printed as "relative% (Gbps)". Min, median and max are the points ranked by relative error, with
their own error in Gbps (the median is the lower one of an even count); the mean averages each.
Rates are wire rates, and C_R is the measured recirculation capacity, as in the plots.
"""

import math
import statistics
import sys

from argparse import ArgumentParser
from collections import defaultdict
from pathlib import Path

from prettytable import PrettyTable

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "plots"))

from utils.recirc_model import tout

DATA_DIR = REPO / "eval" / "data"
MODEL_DATA_FILE = DATA_DIR / "tput_recirc_model.csv"
CAPACITY_DATA_FILE = DATA_DIR / "tput_recirc_capacity.csv"

# As plotted by plots/plot_tput_recirc_model.py.
TIN_GBPS = [10, 50, 100, 200, 400, 800]
TRIPLE_S0 = [0.25, 0.5, 0.75, 1.0]
C_P_GBPS = 100.0
DEFAULT_PKT_SIZE = 256

L1_OVERHEAD_BYTES = 20

# (T_in Gbps, s0, s1)
Point = tuple[float, float, float]


def rows(file: Path, pkt_size: int) -> list[list[str]]:
    with open(file) as f:
        lines = [line.strip().split(",") for line in f.readlines()[1:] if line.strip()]
    return [row for row in lines if int(row[1]) == pkt_size]


def egress_gbps(row: list[str], pkt_size: int) -> float:
    window_ns, egress_pkts = int(row[6]), int(row[8])
    return egress_pkts * (pkt_size + L1_OVERHEAD_BYTES) * 8 / window_ns


def measured_outputs(file: Path, pkt_size: int) -> dict[Point, list[float]]:
    outputs: dict[Point, list[float]] = defaultdict(list)
    for row in rows(file, pkt_size):
        outputs[(int(row[3]) / 1e9, float(row[4]), float(row[5]))].append(egress_gbps(row, pkt_size))
    return outputs


def saturated(point: Point, c_r: float) -> bool:
    tin, s0, s1 = point
    s = [s0, s1][: [s0, s1].index(0)] if 0 in (s0, s1) else [s0, s1]
    return tin * sum(math.prod(s[:i]) for i in range(len(s) + 1)) > c_r


def error_row(name: str, points: list[Point], outputs: dict[Point, list[float]], c_r: float) -> list[str]:
    rel: list[float] = []
    abs_gbps: list[float] = []
    for tin, s0, s1 in points:
        model = tout(tin, [s0, s1], c_r, C_P_GBPS)
        error = abs(statistics.mean(outputs[(tin, s0, s1)]) - model)
        abs_gbps.append(error)
        rel.append(error / model * 100)

    # Min, median and max are points: each shows that point's own error in Gbps.
    by_rel = sorted(range(len(points)), key=lambda i: rel[i])

    def point_error(i: int) -> str:
        return f"{rel[i]:.2f}% ({abs_gbps[i]:.2f}G)"

    return [
        name,
        str(len(points)),
        f"{statistics.mean(rel):.2f}% ({statistics.mean(abs_gbps):.2f}G)",
        point_error(by_rel[0]),
        point_error(by_rel[(len(by_rel) - 1) // 2]),
        point_error(by_rel[-1]),
    ]


def main() -> None:
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=MODEL_DATA_FILE, help="eval/tput_recirc_model.py's output")
    parser.add_argument("--capacity-data", type=Path, default=CAPACITY_DATA_FILE, help="eval/tput_recirc_capacity.py's output")
    parser.add_argument("--pkt-size", type=int, default=DEFAULT_PKT_SIZE)
    parser.add_argument("--saturated", action="store_true", help="Only points that saturate the recirculation port")
    args = parser.parse_args()

    c_r = statistics.mean(egress_gbps(row, args.pkt_size) for row in rows(args.capacity_data, args.pkt_size))
    outputs = measured_outputs(args.data, args.pkt_size)

    plotted = sorted(p for p in outputs if p[0] in TIN_GBPS)
    if args.saturated:
        plotted = [p for p in plotted if saturated(p, c_r)]
    double = [p for p in plotted if p[2] == 0.0]
    triple = [p for p in plotted if p[1] in TRIPLE_S0]

    print(f"C_R = {c_r:.2f} Gbps, {args.pkt_size}B packets{', saturated points only' if args.saturated else ''}")
    table = PrettyTable()
    table.field_names = ["Figure", "Points", "Mean", "Min", "Median", "Max"]
    table.align = "r"
    table.align["Figure"] = "l"
    table.add_row(error_row("double", double, outputs, c_r))
    table.add_row(error_row("triple", triple, outputs, c_r))
    table.add_row(error_row("both", sorted(set(double) | set(triple)), outputs, c_r))
    print(table)


if __name__ == "__main__":
    main()
