#!/usr/bin/env python3

import os

from dataclasses import dataclass
from pathlib import Path

from utils.parser import parse_heatmap_data_file
from utils.plot_config import *
from utils.heatmap import *

import matplotlib.pyplot as plt

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))

PLOTS_DIR = CURRENT_DIR / "plots"
DATA_DIR = CURRENT_DIR / ".." / "eval" / "data"

OUTPUT_FILE = PLOTS_DIR / "tput_experts.pdf"
HORUSEYE_OUTPUT_FILE = PLOTS_DIR / "tput_horuseye_experts.pdf"

TPUT_MPPS_MAX = 2500
# HorusEye is measured on a single DUT pipe (8 ports) and shown multiplied by the DUT's four pipes, as if every pipe
# received the same load. The generator supplies one pipe at most 937 Mpps, so 3,748 Mpps for four.
HORUSEYE_PIPES = 4
HORUSEYE_TPUT_MPPS_MAX = 4000

SYSTEM_NAME = "Tessera"

CHOSEN_WORKLOADS = [Key(s=1.2, churn_fpm=c) for c in [0, 1_000, 10_000, 100_000, 1_000_000]]

NUM_COLUMNS = 5


@dataclass
class Solution:
    name: str
    data_file: Path


@dataclass
class NF:
    name: str
    gallium: Path
    system: Path
    experts: list[Solution]

    def solutions(self) -> list[Solution]:
        return [Solution("Gallium", self.gallium), Solution(SYSTEM_NAME, self.system)] + self.experts


NFS = [
    NF(
        "KVS",
        DATA_DIR / "tput_gallium_kvs.csv",
        DATA_DIR / "tput_synapse_kvs.csv",
        [Solution("NetCache", DATA_DIR / "tput_netcache.csv"), Solution("Switcharoo", DATA_DIR / "tput_switcharoo.csv")],
    ),
    NF("HLL", DATA_DIR / "tput_gallium_hyperloglog.csv", DATA_DIR / "tput_synapse_hyperloglog.csv", [Solution("HyperLogLog", DATA_DIR / "tput_hyperloglog.csv")]),
    NF("SC", DATA_DIR / "tput_gallium_smartcookie.csv", DATA_DIR / "tput_synapse_smartcookie.csv", [Solution("SmartCookie", DATA_DIR / "tput_smartcookie.csv")]),
    NF("M4", DATA_DIR / "tput_gallium_meta4.csv", DATA_DIR / "tput_synapse_meta4.csv", [Solution("Meta4", DATA_DIR / "tput_meta4.csv")]),
    NF("NB", DATA_DIR / "tput_gallium_netbeacon.csv", DATA_DIR / "tput_synapse_netbeacon.csv", [Solution("NetBeacon", DATA_DIR / "tput_netbeacon.csv")]),
]

# HorusEye gets a figure of its own: it is measured on one DUT pipe instead of the whole testbed.
HORUSEYE = NF("HE", DATA_DIR / "tput_gallium_horuseye.csv", DATA_DIR / "tput_synapse_horuseye.csv", [Solution("HorusEye", DATA_DIR / "tput_horuseye.csv")])

NUM_AUTOMATIC_SOLUTIONS = 2

LEGEND_STYLE = dict(columnspacing=0.6, handlelength=1.2, handletextpad=0.4)


def parse_mpps(solution: Solution) -> tuple[list[float], list[float]]:
    data = parse_heatmap_data_file(solution.data_file).filter(CHOSEN_WORKLOADS)
    avg_mpps = [x.dut_egress_pps / 1e6 for x in data.get_avg_values().values()]
    stdev_mpps = [x.dut_egress_pps / 1e6 for x in data.get_stdev_values().values()]
    assert len(avg_mpps) == len(CHOSEN_WORKLOADS)
    return avg_mpps, stdev_mpps


def plot(nfs: list[NF], num_columns: int, tput_mpps_max: int, fig_width: float, output_file: Path, scale: int = 1):
    num_rows = math.ceil(len(nfs) / num_columns)
    fig, axes = plt.subplots(num_rows, num_columns, sharex=True, sharey=True, constrained_layout=True, squeeze=False)

    label_size = plt.rcParams["axes.labelsize"]
    ind = np.arange(len(CHOSEN_WORKLOADS))
    group_width = 0.8

    # Gallium and the system have the same bars in every panel, so one panel's stand for all of them in the legend.
    automatic_solutions_bars = []

    for ax, nf in zip(axes.flat, nfs):
        solutions = nf.solutions()
        bar_width = group_width / len(solutions)

        bars = []
        for i, (solution, hatch, color) in enumerate(zip(solutions, hatch_list, paper_colors)):
            avg_mpps, stdev_mpps = parse_mpps(solution)
            avg_mpps = [x * scale for x in avg_mpps]
            stdev_mpps = [x * scale for x in stdev_mpps]
            pos = ind - group_width / 2 + bar_width * (i + 0.5)
            bars.append(ax.bar(pos, avg_mpps, bar_width, yerr=stdev_mpps, alpha=0.99, hatch=hatch, error_kw=dict(lw=1, capsize=1, capthick=0.3), color=color))

        if not automatic_solutions_bars:
            automatic_solutions_bars = bars[:NUM_AUTOMATIC_SOLUTIONS]

        ax.set_ylim(ymin=0, ymax=tput_mpps_max)
        ax.set_yticks(np.arange(0, tput_mpps_max + 1, tput_mpps_max / 5))
        ax.set_xticks(ind, [whole_number_to_label(key.churn_fpm) for key in CHOSEN_WORKLOADS])
        ax.tick_params(axis="both", length=0)
        ax.grid(visible=False, axis="x")

        # A figure of a single NF names every solution in one legend, and its caption names the NF.
        if len(nfs) == 1:
            fig.legend(bars, [solution.name for solution in solutions], loc="upper center", bbox_to_anchor=(0.5, 1.1), ncols=len(solutions), **LEGEND_STYLE)
            continue

        # Each NF names its own expert solutions, one per row, beside the NF's name.
        ax.set_title(nf.name, fontsize=label_size, pad=3, loc="left")
        ax.legend(
            bars[NUM_AUTOMATIC_SOLUTIONS:],
            [expert.name for expert in nf.experts],
            loc="lower right",
            bbox_to_anchor=(1.0, 1.0),
            ncols=1,
            labelspacing=0.1,
            borderaxespad=0.1,
            borderpad=0.1,
            fontsize="small",
            **LEGEND_STYLE,
        )

    # A slot left empty in the last row hides its axes, and the panel above it shows the x tick labels instead.
    for empty_slot in range(len(nfs), num_rows * num_columns):
        axes.flat[empty_slot].axis("off")
        axes.flat[empty_slot - num_columns].xaxis.set_tick_params(labelbottom=True)

    fig.supylabel("Tput (Mpps)", fontsize=label_size)
    fig.supxlabel("Churn (fpm)", fontsize=label_size)

    if len(nfs) > 1:
        fig.legend(automatic_solutions_bars, ["Gallium", SYSTEM_NAME], loc="lower center", bbox_to_anchor=(0.5, 1.0), ncols=NUM_AUTOMATIC_SOLUTIONS, **LEGEND_STYLE)

    fig.set_size_inches(fig_width, height * (0.65 if num_rows > 1 or len(nfs) == 1 else 0.75) * num_rows)

    print("-> ", output_file)
    plt.savefig(str(output_file), bbox_inches="tight", pad_inches=0.01)


if __name__ == "__main__":
    plot(NFS, NUM_COLUMNS, TPUT_MPPS_MAX, width_full, OUTPUT_FILE)
    plot([HORUSEYE], 1, HORUSEYE_TPUT_MPPS_MAX, width, HORUSEYE_OUTPUT_FILE, scale=HORUSEYE_PIPES)
