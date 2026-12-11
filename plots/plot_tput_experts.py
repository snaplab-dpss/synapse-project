#!/usr/bin/env python3

import os

from dataclasses import dataclass
from typing import Optional
from pathlib import Path

from utils.parser import parse_heatmap_data_file
from utils.plot_config import *
from utils.heatmap import *

import matplotlib.pyplot as plt

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))

PLOTS_DIR = CURRENT_DIR / "plots"
DATA_DIR = CURRENT_DIR / ".." / "eval" / "data"

OUTPUT_FILE = PLOTS_DIR / "tput_experts.pdf"

TPUT_MPPS_MAX = 2500

SYSTEM_NAME = "Tessera"

CHOSEN_WORKLOADS = [Key(s=1.2, churn_fpm=c) for c in [0, 1_000, 10_000, 100_000, 1_000_000]]


# MOCK: these NFs have no throughput sweep yet. Until they do, their panels carry a "MOCK DATA" watermark. Remove an NF
# from here, and give its solutions their data files, when its sweep lands.
#  - NetBeacon shows the rates the performance oracle estimates for the synthesized solutions (the testbed's line rate
#    for the system's, the controller's capacity for Gallium's, whose state is all on the controller), and line rate for
#    the expert's.
#  - PRECISION has no solutions yet, so its panel shows no bars.
MOCK_MPPS = {
    "NB": {"Gallium": 0, SYSTEM_NAME: 2269, "NetBeacon": 2269},
    "HH": {},
}

NUM_COLUMNS = 3


@dataclass
class Solution:
    name: str
    data_file: Optional[Path]

    def is_mock(self) -> bool:
        return self.data_file is None


@dataclass
class NF:
    name: str
    gallium: Optional[Path]
    system: Optional[Path]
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
    NF("HLL", DATA_DIR / "tput_gallium_hyperloglog.csv", DATA_DIR / "tput_synapse_hyperloglog.csv", [Solution("BeauCoup", DATA_DIR / "tput_hyperloglog.csv")]),
    NF("SC", DATA_DIR / "tput_gallium_smartcookie.csv", DATA_DIR / "tput_synapse_smartcookie.csv", [Solution("SmartCookie", DATA_DIR / "tput_smartcookie.csv")]),
    NF("M4", DATA_DIR / "tput_gallium_meta4.csv", DATA_DIR / "tput_synapse_meta4.csv", [Solution("Meta4", DATA_DIR / "tput_meta4.csv")]),
    NF("NB", None, None, [Solution("NetBeacon", None)]),
    NF("HH", None, None, [Solution("PRECISION", None)]),
]

NUM_AUTOMATIC_SOLUTIONS = 2

LEGEND_STYLE = dict(columnspacing=0.6, handlelength=1.2, handletextpad=0.4)


def parse_mpps(nf: NF, solution: Solution) -> tuple[list[float], list[float]]:
    if solution.is_mock():
        return [MOCK_MPPS[nf.name].get(solution.name, 0)] * len(CHOSEN_WORKLOADS), [0] * len(CHOSEN_WORKLOADS)

    data = parse_heatmap_data_file(solution.data_file).filter(CHOSEN_WORKLOADS)
    avg_mpps = [x.dut_egress_pps / 1e6 for x in data.get_avg_values().values()]
    stdev_mpps = [x.dut_egress_pps / 1e6 for x in data.get_stdev_values().values()]
    assert len(avg_mpps) == len(CHOSEN_WORKLOADS)
    return avg_mpps, stdev_mpps


def plot():
    num_rows = math.ceil(len(NFS) / NUM_COLUMNS)
    fig, axes = plt.subplots(num_rows, NUM_COLUMNS, sharex=True, sharey=True, constrained_layout=True)

    label_size = plt.rcParams["axes.labelsize"]
    ind = np.arange(len(CHOSEN_WORKLOADS))
    group_width = 0.8

    # Gallium and the system have the same bars in every panel, so one panel's stand for all of them in the legend.
    automatic_solutions_bars = []

    for ax, nf in zip(axes.flat, NFS):
        solutions = nf.solutions()
        bar_width = group_width / len(solutions)

        bars = []
        for i, (solution, hatch, color) in enumerate(zip(solutions, hatch_list, paper_colors)):
            avg_mpps, stdev_mpps = parse_mpps(nf, solution)
            pos = ind - group_width / 2 + bar_width * (i + 0.5)
            bars.append(ax.bar(pos, avg_mpps, bar_width, yerr=stdev_mpps, alpha=0.99, hatch=hatch, error_kw=dict(lw=1, capsize=1, capthick=0.3), color=color))

        if not automatic_solutions_bars:
            automatic_solutions_bars = bars[:NUM_AUTOMATIC_SOLUTIONS]

        if any(solution.is_mock() for solution in solutions):
            ax.text(0.5, 0.5, "MOCK DATA", transform=ax.transAxes, ha="center", va="center", rotation=25, fontsize=12, fontweight="bold", color="red", bbox=dict(facecolor="white", edgecolor="red", pad=1.5))

        ax.set_ylim(ymin=0, ymax=TPUT_MPPS_MAX)
        ax.set_yticks(np.arange(0, TPUT_MPPS_MAX + 1, TPUT_MPPS_MAX / 5))
        ax.set_xticks(ind, [whole_number_to_label(key.churn_fpm) for key in CHOSEN_WORKLOADS])
        ax.tick_params(axis="both", length=0)
        ax.grid(visible=False, axis="x")

        # Each NF names its own expert solutions, beside the NF's name.
        ax.set_title(nf.name, fontsize=label_size, pad=3, loc="left")
        ax.legend(
            bars[NUM_AUTOMATIC_SOLUTIONS:],
            [expert.name for expert in nf.experts],
            loc="lower right",
            bbox_to_anchor=(1.0, 1.0),
            ncols=len(nf.experts),
            borderaxespad=0.1,
            borderpad=0.1,
            fontsize="small",
            **LEGEND_STYLE,
        )

    fig.supylabel("Tput (Mpps)", fontsize=label_size)
    fig.supxlabel("Churn (fpm)", fontsize=label_size)

    fig.legend(automatic_solutions_bars, ["Gallium", SYSTEM_NAME], loc="upper center", bbox_to_anchor=(0.5, 1.1), ncols=NUM_AUTOMATIC_SOLUTIONS, **LEGEND_STYLE)

    fig.set_size_inches(width_full, height * 0.65 * num_rows)

    print("-> ", OUTPUT_FILE)
    plt.savefig(str(OUTPUT_FILE), bbox_inches="tight", pad_inches=0.01)


if __name__ == "__main__":
    plot()
