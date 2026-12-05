#!/usr/bin/env python3
"""The recirculation performance model against hardware: lines are the model, markers the mean
output measured by eval/tput_recirc_model.py over its iterations, with their standard deviation.

One small panel per offered load T_in, all with the same axes:
  - double: x = s0 (s1 = 0);
  - triple: x = s1, one line per s0 in each panel;
  - triple grid: the triple figure with one row per s0, one line per panel.
Colour means s0 wherever s0 is a series.

C_R comes from eval/tput_recirc_capacity.py when that data exists for the packet size plotted.
Rates are wire rates (frame + preamble + inter-frame gap), so a full 100G port reads 100G.
"""

import argparse
import os
import statistics

from collections import defaultdict
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np

from matplotlib.lines import Line2D

from utils.plot_config import *
from utils.recirc_model import tout

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PLOTS_DIR = CURRENT_DIR / "plots"
DATA_DIR = CURRENT_DIR / ".." / "eval" / "data"

MODEL_DATA_FILE = DATA_DIR / "tput_recirc_model.csv"
CAPACITY_DATA_FILE = DATA_DIR / "tput_recirc_capacity.csv"

DOUBLE_OUTPUT_FILE = PLOTS_DIR / "tput_recirc_model_double.pdf"
TRIPLE_OUTPUT_FILE = PLOTS_DIR / "tput_recirc_model_triple.pdf"
TRIPLE_GRID_OUTPUT_FILE = PLOTS_DIR / "tput_recirc_model_triple_grid.pdf"

L1_OVERHEAD_BYTES = 20
C_P_GBPS = 100.0
DEFAULT_C_R_GBPS = 125.0
DEFAULT_PKT_SIZE = 256

TIN_GBPS = [10, 50, 100, 200, 400, 800]
TRIPLE_S0 = [0.25, 0.5, 0.75, 1.0]

# A measured offered load this far from the requested one is reported: the model line is drawn at
# the requested load.
TIN_TOLERANCE = 0.02

MODEL_RESOLUTION = 101

# The series colours of the paper's other figures (plot_kvs_tput.py, plot_resources_over_churn.py), in order.
PAPER_COLORS = ["#2400D8", "#3D87FF", "#FF7F00", "#FF3D3D", "#293132", "#00A878"]

SINGLE_SERIES_COLOR = PAPER_COLORS[0]
S0_COLORS = PAPER_COLORS[: len(TRIPLE_S0)]
S0_MARKERS = ["o", "s", "^", "D"]

LINE_WIDTH = 1.35
# No white marker edge: at one marker per 0.1 of s, edges would cut the model line into dashes.
MARKER_SIZE = 3.0
# Every panel of every figure is drawn this tall; each figure's height follows from it.
PANEL_HEIGHT_PT = 26.7

# (tin, s0, s1) -> per-iteration output, Gbps
Measurements = dict[tuple[float, float, float], list[float]]


def wire_gbps(pkts: int, pkt_size: int, window_ns: int) -> float:
    return pkts * (pkt_size + L1_OVERHEAD_BYTES) * 8 / window_ns


def parse_rows(file: Path, pkt_size: int) -> list[list[str]]:
    if not file.exists():
        return []
    with open(file) as f:
        rows = [line.strip().split(",") for line in f.readlines()[1:] if line.strip()]
    return [row for row in rows if int(row[1]) == pkt_size]


def row_point(row: list[str]) -> tuple[float, float, float]:
    return int(row[3]) / 1e9, float(row[4]), float(row[5])


def parse_measurements(file: Path, pkt_size: int) -> Measurements:
    egress: Measurements = defaultdict(list)
    ingress: Measurements = defaultdict(list)
    inputs: dict[tuple[float, float, float], set[int]] = defaultdict(set)

    for row in parse_rows(file, pkt_size):
        point = row_point(row)
        window_ns, nb_in, nb_out = int(row[6]), int(row[7]), int(row[8])
        egress[point].append(wire_gbps(nb_out, pkt_size, window_ns))
        ingress[point].append(wire_gbps(nb_in, pkt_size, window_ns))
        inputs[point].add(int(row[2]))

    mixed = {point: sorted(n) for point, n in inputs.items() if len(n) > 1}
    if mixed:
        raise ValueError(f"{file} measures these points with different numbers of inputs: {mixed}")

    for (tin, s0, s1), values in ingress.items():
        measured = statistics.mean(values)
        if abs(measured - tin) > TIN_TOLERANCE * tin:
            print(f"WARNING: T_in={tin}G s0={s0} s1={s1} was offered {measured:.2f}G")

    return egress


def capacity_gbps(file: Path, pkt_size: int) -> float:
    rows = parse_rows(file, pkt_size)
    if not rows:
        print(f"No recirculation capacity measured for {pkt_size}B packets, using C_R={DEFAULT_C_R_GBPS}G")
        return DEFAULT_C_R_GBPS

    values = [wire_gbps(int(row[8]), pkt_size, int(row[6])) for row in rows]
    c_r = statistics.mean(values)
    stdev = statistics.stdev(values) if len(values) > 1 else 0
    print(f"C_R={c_r:.2f}G (stdev {stdev:.2f}G, {len(values)} iterations, {pkt_size}B packets)")
    return c_r


def mean_stdev(values: list[float]) -> tuple[float, float]:
    return statistics.mean(values), statistics.stdev(values) if len(values) > 1 else 0.0


def plot_series(ax, xs, model_ys, measured: list[tuple[float, list[float]]], color, marker) -> None:
    """One model line, and the mean of each measured point with its standard deviation."""
    ax.plot(xs, model_ys, color=color, linestyle="-", linewidth=LINE_WIDTH)
    if not measured:
        return
    means = [mean_stdev(values) for _, values in measured]
    ax.errorbar(
        [x for x, _ in measured],
        [mean for mean, _ in means],
        yerr=[stdev for _, stdev in means],
        linestyle="None",
        color=color,
        marker=marker,
        markersize=MARKER_SIZE,
        markeredgewidth=0,
        capsize=capsize,
        capthick=capthick,
        elinewidth=elinewidth,
        clip_on=False,
        zorder=3,
    )


def measured_along(measurements: Measurements, xs, point_of_x) -> list[tuple[float, list[float]]]:
    """The measurements at the x values whose point (tin, s0, s1) was measured."""
    found = []
    for x in np.round(xs, 2):
        point = point_of_x(float(x))
        if point in measurements:
            found.append((float(x), measurements[point]))
    return found


def plot_sweep(ax, measurements: Measurements, c_r: float, tin: float, point_of_x, color, marker) -> None:
    """Model and measurements at offered load tin, where point_of_x(x) gives (s0, s1)."""
    xs = np.linspace(0, 1, MODEL_RESOLUTION)
    model = [tout(tin, list(point_of_x(x)), c_r, C_P_GBPS) for x in xs]
    measured = measured_along(measurements, xs, lambda x: (float(tin), *point_of_x(x)))
    plot_series(ax, xs, model, measured, color, marker)


def style_panel(ax, tin: float, xlabel: str, leftmost: bool) -> None:
    ax.set_xlim(0, 1)
    ax.set_ylim(0, 105)
    ax.set_xticks([0, 0.5, 1], ["0", "0.5", "1"])
    ax.set_yticks([0, 25, 50, 75, 100], ["0", "", "50", "", "100"])
    ax.set_xlabel(xlabel)
    ax.set_title(f"$T_{{\\text{{in}}}}$={tin:g}G", pad=2)
    ax.tick_params(pad=1.5)
    if leftmost:
        ax.set_ylabel("Tput (Gbps)")
    else:
        ax.tick_params(labelleft=False)


def save(fig, file: Path) -> None:
    """Resize the figure so its panels come out PANEL_HEIGHT_PT tall, then write it."""
    for _ in range(4):
        fig.canvas.draw()
        width, height = fig.get_size_inches()
        panel = fig.axes[0].get_position().height * height * 72
        if abs(panel - PANEL_HEIGHT_PT) < 0.05:
            break
        rows = fig.axes[0].get_gridspec().nrows
        fig.set_size_inches(width, height + rows * (PANEL_HEIGHT_PT - panel) / 72)
    fig.savefig(str(file))
    plt.close(fig)
    print(f"-> {file}")


def s0_legend(fig) -> None:
    handles = [
        Line2D([], [], color=color, marker=marker, linestyle="-", linewidth=LINE_WIDTH, markersize=MARKER_SIZE, markeredgewidth=0)
        for color, marker in zip(S0_COLORS, S0_MARKERS)
    ]
    fig.legend(
        handles,
        [f"$s_0$={s0:g}" for s0 in TRIPLE_S0],
        loc="outside upper center",
        ncols=len(TRIPLE_S0),
        handlelength=2.5,
        handletextpad=0.4,
        columnspacing=1.2,
        # The style's legend size (scriptsize) is smaller than the panel titles and ticks around it.
        fontsize=doc.footnotesize,
    )


def plot_double(measurements: Measurements, c_r: float) -> None:
    fig, axes = plt.subplots(1, len(TIN_GBPS), constrained_layout=True, figsize=figsize_full)
    for k, (ax, tin) in enumerate(zip(axes, TIN_GBPS)):
        plot_sweep(ax, measurements, c_r, tin, lambda s0: (s0, 0.0), SINGLE_SERIES_COLOR, "o")
        style_panel(ax, tin, "$s_0$", k == 0)
    save(fig, DOUBLE_OUTPUT_FILE)


def plot_triple(measurements: Measurements, c_r: float) -> None:
    fig, axes = plt.subplots(1, len(TIN_GBPS), constrained_layout=True, figsize=figsize_full)
    for k, (ax, tin) in enumerate(zip(axes, TIN_GBPS)):
        for s0, color, marker in zip(TRIPLE_S0, S0_COLORS, S0_MARKERS):
            plot_sweep(ax, measurements, c_r, tin, lambda s1, s0=s0: (s0, s1), color, marker)
        style_panel(ax, tin, "$s_1$", k == 0)
    s0_legend(fig)
    save(fig, TRIPLE_OUTPUT_FILE)


def plot_triple_grid(measurements: Measurements, c_r: float) -> None:
    """The triple figure with one row per s0: a single line per panel."""
    fig, axes = plt.subplots(len(TRIPLE_S0), len(TIN_GBPS), sharex=True, constrained_layout=True, figsize=figsize_full)
    for row, (s0, color, marker) in enumerate(zip(TRIPLE_S0, S0_COLORS, S0_MARKERS)):
        for k, tin in enumerate(TIN_GBPS):
            ax = axes[row][k]
            plot_sweep(ax, measurements, c_r, tin, lambda s1: (s0, s1), color, marker)
            style_panel(ax, tin, "$s_1$" if row == len(TRIPLE_S0) - 1 else "", k == 0)
            ax.set_ylabel("")
            if row:
                ax.set_title("")
    fig.supylabel("Tput (Gbps)")
    s0_legend(fig)
    save(fig, TRIPLE_GRID_OUTPUT_FILE)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pkt-size", type=int, default=DEFAULT_PKT_SIZE)
    parser.add_argument("--data", type=Path, default=MODEL_DATA_FILE, help="eval/tput_recirc_model.py's output")
    parser.add_argument("--capacity-data", type=Path, default=CAPACITY_DATA_FILE, help="eval/tput_recirc_capacity.py's output")
    args = parser.parse_args()

    PLOTS_DIR.mkdir(parents=True, exist_ok=True)

    c_r = capacity_gbps(args.capacity_data, args.pkt_size)
    measurements = parse_measurements(args.data, args.pkt_size)
    if not measurements:
        print(f"No measurements in {args.data} for {args.pkt_size}B packets: plotting the model alone")

    plot_double(measurements, c_r)
    plot_triple(measurements, c_r)
    plot_triple_grid(measurements, c_r)


if __name__ == "__main__":
    main()
