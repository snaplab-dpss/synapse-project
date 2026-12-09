#!/usr/bin/env python3

import math
import os

from pathlib import Path
from argparse import ArgumentParser
from itertools import product
from statistics import mean, stdev
from prettytable import PrettyTable

from utils.tofino_resource_parser import calculate_lines_of_p4_code, parse_tofino_resources_file, Resources
from utils.parser import parse_heatmap_data_file
from utils.plot_config import *
from utils.heatmap import *

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PROJECT_DIR = (CURRENT_DIR / "..").resolve()
PLOTS_DIR = CURRENT_DIR / "plots"

SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"

TARGET_NFS = ["fw", "nat", "psd", "cl", "kvs", "hyperloglog", "meta4", "smartcookie", "pol", "hhh", "netbeacon"]

# Legend labels; NFs missing from this map are shown as their upper-cased name.
NF_LABELS = {"hyperloglog": "HLL", "smartcookie": "SC", "meta4": "M4", "pol": "Pol", "netbeacon": "NB"}

# Fixed per NF so a series keeps its look whichever subset --nfs selects. Every hatch is unique:
# eleven colours cannot all stay distinguishable, so the hatch alone must identify a series.
NF_STYLES = {
    "fw": (paper_colors[0], "//////"),
    "nat": ("#3D87FF", "\\\\\\\\\\\\"),
    "psd": ("#FF7F00", "xxxxx"),
    "cl": ("#FF3D3D", "........"),
    "kvs": ("#293132", "|||||||"),
    "hyperloglog": ("#00A878", "++++"),
    "meta4": ("#B5179E", "-----"),
    "smartcookie": ("#88CCEE", "OO"),
    "pol": ("#FFD92F", "****"),
    "hhh": ("#8C564B", "/o"),
    "netbeacon": ("#7F7F7F", "\\o"),
}

DEFAULT_TOTAL_FLOWS = [40_000]
DEFAULT_CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
DEFAULT_ZIPF_PARAMS = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0, 1.2]

OUTPUT_FILE = PLOTS_DIR / "resources_over_churn.pdf"


def build_synapse_nf_name(nf: str, total_flows: int, churn: int, zipf: float) -> str:
    dist = f"{'unif' if zipf == 0.0 else 'zipf'}{str(int(zipf) if int(zipf) == zipf else zipf).replace('.', '_') if zipf != 0.0 else ''}"
    heuristic = "max-tput"
    return f"{nf}-f{total_flows}-c{churn}-{dist}-h{heuristic}"


def plot(data: dict[str, dict[int, tuple[Resources, Resources]]]):
    churns = sorted(list(set(churn for nf_data in data.values() for churn in nf_data)))

    ind = np.arange(len(churns))
    bar_width = 0.8 / len(data)

    fig, ax = plt.subplots(constrained_layout=True)

    ax.set_ylim(ymin=0, ymax=100)
    ax.set_ylabel("Stages (\\%)")
    ax.set_yticks(np.arange(0, 100 + 1, 100 / 5))

    pos = ind
    for nf, nf_data in data.items():
        color, hatch = NF_STYLES[nf]
        ys = []
        yerrs = []
        for churn in churns:
            ys.append(nf_data[churn][0].stages * 100)
            yerrs.append(nf_data[churn][1].stages * 100)
        ax.bar(pos, ys, bar_width, yerr=yerrs, label=NF_LABELS.get(nf, nf.upper()), alpha=0.99, hatch=hatch, error_kw=dict(lw=1, capsize=1, capthick=0.3), color=color)
        pos = pos + bar_width

    labels = [whole_number_to_label(churn) for churn in churns]

    ax.set_xlabel("Churn (fpm)")
    ax.set_xticks(ind + bar_width * (len(data) - 1) / 2, labels)
    ax.tick_params(axis="both", length=0)
    ax.grid(visible=False, axis="x")

    handles, nf_labels = ax.get_legend_handles_labels()
    ncols = math.ceil(len(handles) / 2)
    # The legend fills column by column; order the entries so each row reads in bar order.
    order = [row * ncols + col for col in range(ncols) for row in range(2) if row * ncols + col < len(handles)]
    ax.legend(
        [handles[i] for i in order],
        [nf_labels[i] for i in order],
        bbox_to_anchor=(0.5, 1.02),
        loc="lower center",
        ncols=ncols,
        columnspacing=0.6,
        handletextpad=0.2,
        fontsize="small",
    )
    fig.set_size_inches(width, height * 0.8)

    print("-> ", OUTPUT_FILE)
    plt.savefig(str(OUTPUT_FILE), bbox_inches="tight", pad_inches=0)


if __name__ == "__main__":
    description = "Synapse batcher script. This will run synapse against a batch of NFs and profiling reports."
    description += f" Synthesized dir: {SYNTHESIZED_DIR}."

    parser = ArgumentParser(description=description)

    parser.add_argument("--nfs", type=str, choices=TARGET_NFS, nargs="+", default=TARGET_NFS, help="Target NFs")
    parser.add_argument("--total-flows", type=int, nargs="+", default=DEFAULT_TOTAL_FLOWS, help="Total flows to generate")
    parser.add_argument("--zipf-params", type=float, nargs="+", default=DEFAULT_ZIPF_PARAMS, help="Zipf parameters")
    parser.add_argument("--churns", type=int, nargs="+", default=DEFAULT_CHURN_FPM, help="Churn rate (fpm)")

    args = parser.parse_args()

    Path.mkdir(SYNTHESIZED_DIR, exist_ok=True)

    resources_per_nf_per_churn = {nf: {} for nf in args.nfs}

    for nf in args.nfs:
        for total_flows, churn, zipf in product(args.total_flows, args.churns, args.zipf_params):
            nf_name = build_synapse_nf_name(nf, total_flows, churn, zipf)

            p4_file = SYNTHESIZED_DIR / f"{nf_name}.p4"
            resources_file = SYNTHESIZED_DIR / f"{nf_name}-resources.txt"

            assert p4_file.exists(), f"Synthesized P4 file {p4_file} does not exist!"
            assert resources_file.exists(), f"Synthesized resources file {resources_file} does not exist!"

            resources = parse_tofino_resources_file(resources_file)

            if churn not in resources_per_nf_per_churn[nf]:
                resources_per_nf_per_churn[nf][churn] = []
            resources_per_nf_per_churn[nf][churn].append(resources)

    avg_resources_per_nf_per_churn = {nf: {} for nf in args.nfs}

    for nf in args.nfs:
        for churn in resources_per_nf_per_churn[nf]:
            avg_resources = Resources(
                stages=mean([r.stages for r in resources_per_nf_per_churn[nf][churn]]),
                sram=mean([r.sram for r in resources_per_nf_per_churn[nf][churn]]),
                vliw=mean([r.vliw for r in resources_per_nf_per_churn[nf][churn]]),
                match_xbar=mean([r.match_xbar for r in resources_per_nf_per_churn[nf][churn]]),
            )
            stdev_resources = Resources(
                stages=stdev([r.stages for r in resources_per_nf_per_churn[nf][churn]]),
                sram=stdev([r.sram for r in resources_per_nf_per_churn[nf][churn]]),
                vliw=stdev([r.vliw for r in resources_per_nf_per_churn[nf][churn]]),
                match_xbar=stdev([r.match_xbar for r in resources_per_nf_per_churn[nf][churn]]),
            )

            avg_resources_per_nf_per_churn[nf][churn] = (avg_resources, stdev_resources)

    plot(avg_resources_per_nf_per_churn)
