#!/usr/bin/env python3

import os
import statistics

from dataclasses import dataclass
from typing import Tuple
from pathlib import Path
import matplotlib.pyplot as plt
from matplotlib.ticker import MultipleLocator

from utils.plot_config import *
from utils.parser import parse_heatmap_data_file

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PLOTS_DIR = CURRENT_DIR / "plots"
DATA_DIR = CURRENT_DIR / ".." / "eval" / "data"

TG_DATA_FILE = DATA_DIR / "tput_testbed_tg.csv"
TA_DATA_FILE = DATA_DIR / "tput_testbed_ta.csv"

TG_PPS_OUTPUT_FILE = PLOTS_DIR / "tput_testbed_tg_pps.pdf"
TA_PPS_OUTPUT_FILE = PLOTS_DIR / "tput_testbed_ta_pps.pdf"

TG_BPS_OUTPUT_FILE = PLOTS_DIR / "tput_testbed_tg_bps.pdf"
TG_PPS_AND_BPS_OUTPUT_FILE = PLOTS_DIR / "tput_testbed_tg_pps_bps.pdf"
TA_BPS_OUTPUT_FILE = PLOTS_DIR / "tput_testbed_ta_bps.pdf"


@dataclass
class Data:
    requested_bps: Tuple[float, float]
    pktgen_bps: Tuple[float, float]
    pktgen_pps: Tuple[float, float]
    dut_ingress_bps: Tuple[float, float]
    dut_ingress_pps: Tuple[float, float]
    dut_egress_bps: Tuple[float, float]
    dut_egress_pps: Tuple[float, float]


def parse_data_file(file: Path) -> dict[int, Data]:
    raw_data = {}
    with open(file, "r") as f:
        lines = f.readlines()
        for line in lines[1:]:
            parts = line.split(",")
            assert len(parts) == 9
            pkt_size = int(parts[1])
            requested_bps = int(parts[2])
            pktgen_bps = int(parts[3])
            pktgen_pps = int(parts[4])
            dut_ingress_bps = int(parts[5])
            dut_ingress_pps = int(parts[6])
            dut_egress_bps = int(parts[7])
            dut_egress_pps = int(parts[8])

            if pkt_size not in raw_data:
                raw_data[pkt_size] = []
            raw_data[pkt_size].append(
                (
                    requested_bps,
                    pktgen_bps,
                    pktgen_pps,
                    dut_ingress_bps,
                    dut_ingress_pps,
                    dut_egress_bps,
                    dut_egress_pps,
                )
            )

    data = {}
    for pkt_size in raw_data.keys():
        if len(raw_data[pkt_size]) == 1:
            avg_requested_bps = raw_data[pkt_size][0][0]
            avg_pktgen_bps = raw_data[pkt_size][0][1]
            avg_pktgen_pps = raw_data[pkt_size][0][2]
            avg_dut_ingress_bps = raw_data[pkt_size][0][3]
            avg_dut_ingress_pps = raw_data[pkt_size][0][4]
            avg_dut_egress_bps = raw_data[pkt_size][0][5]
            avg_dut_egress_pps = raw_data[pkt_size][0][6]

            stdev_requested_bps = 0
            stdev_pktgen_bps = 0
            stdev_pktgen_pps = 0
            stdev_dut_ingress_bps = 0
            stdev_dut_ingress_pps = 0
            stdev_dut_egress_bps = 0
            stdev_dut_egress_pps = 0
        else:
            avg_requested_bps = statistics.mean([x[0] for x in raw_data[pkt_size]])
            avg_pktgen_bps = statistics.mean([x[1] for x in raw_data[pkt_size]])
            avg_pktgen_pps = statistics.mean([x[2] for x in raw_data[pkt_size]])
            avg_dut_ingress_bps = statistics.mean([x[3] for x in raw_data[pkt_size]])
            avg_dut_ingress_pps = statistics.mean([x[4] for x in raw_data[pkt_size]])
            avg_dut_egress_bps = statistics.mean([x[5] for x in raw_data[pkt_size]])
            avg_dut_egress_pps = statistics.mean([x[6] for x in raw_data[pkt_size]])

            stdev_requested_bps = statistics.stdev([x[0] for x in raw_data[pkt_size]])
            stdev_pktgen_bps = statistics.stdev([x[1] for x in raw_data[pkt_size]])
            stdev_pktgen_pps = statistics.stdev([x[2] for x in raw_data[pkt_size]])
            stdev_dut_ingress_bps = statistics.stdev([x[3] for x in raw_data[pkt_size]])
            stdev_dut_ingress_pps = statistics.stdev([x[4] for x in raw_data[pkt_size]])
            stdev_dut_egress_bps = statistics.stdev([x[5] for x in raw_data[pkt_size]])
            stdev_dut_egress_pps = statistics.stdev([x[6] for x in raw_data[pkt_size]])

        data[pkt_size] = Data(
            (avg_requested_bps, stdev_requested_bps),
            (avg_pktgen_bps, stdev_pktgen_bps),
            (avg_pktgen_pps, stdev_pktgen_pps),
            (avg_dut_ingress_bps, stdev_dut_ingress_bps),
            (avg_dut_ingress_pps, stdev_dut_ingress_pps),
            (avg_dut_egress_bps, stdev_dut_egress_bps),
            (avg_dut_egress_pps, stdev_dut_egress_pps),
        )

    return data


TG_REPLICATION_FACTOR = 30


Rates = list[Tuple[float, float]]


def draw_bars(pktgen_ax, tg_ax, pktgen: Rates, tg_egress: Rates, pktgen_bar_width: float, tg_bar_width: float, capsize: float, labelled: bool):
    """Draws the DPDK TG rate on one panel and, on the other, the rate the Tofino TG should emit when replicating that
    traffic beside the measured one. Rates are (mean, stdev)."""
    expected_tg_egress = [(TG_REPLICATION_FACTOR * avg, TG_REPLICATION_FACTOR * stdev) for avg, stdev in pktgen]

    ind = np.arange(len(pktgen))
    series = [
        (pktgen_ax, ind, pktgen_bar_width, "DPDK TG", pktgen),
        (tg_ax, ind - tg_bar_width / 2, tg_bar_width, "Expected Tofino TG", expected_tg_egress),
        (tg_ax, ind + tg_bar_width / 2, tg_bar_width, "Actual Tofino TG", tg_egress),
    ]

    for (ax, pos, bar_width, label, rates), hatch, color in zip(series, hatch_list, paper_colors):
        y = [avg for avg, _ in rates]
        yerr = [stdev for _, stdev in rates]
        ax.bar(pos, y, bar_width, label=label if labelled else None, alpha=0.99, hatch=hatch, color=color)
        ax.errorbar(pos, y, yerr=yerr, fmt="none", capsize=capsize, markeredgewidth=markeredgewidth, elinewidth=elinewidth, color="black")


def set_y_axis(ax, ymax: int, major_step: int):
    ax.set_ylim(ymin=0, ymax=ymax)
    ax.set_yticks(range(0, ymax + 1, major_step))
    ax.yaxis.set_minor_locator(MultipleLocator(major_step / 2))
    ax.grid(visible=False, axis="x")
    ax.tick_params(axis="x", length=0)


def plot(
    pktgen: Rates,
    tg_egress: Rates,
    pkt_sizes: list[int],
    unit: str,
    pktgen_major_step: int,
    legend_loc: str,
    file: Path,
):
    """Draws one unit's rates on two stacked panels, the lower one's scale being the upper one's times the TG
    replication factor."""
    fig, (pktgen_ax, tg_ax) = plt.subplots(2, 1, sharex=True, constrained_layout=True)

    pktgen_ymax = 3 * pktgen_major_step
    pktgen_minor_step = pktgen_major_step / 2

    for ax, scale in ((pktgen_ax, 1), (tg_ax, TG_REPLICATION_FACTOR)):
        ax.set_ylim(ymin=0, ymax=scale * pktgen_ymax)
        ax.set_yticks([scale * tick for tick in range(pktgen_major_step, pktgen_ymax + 1, pktgen_major_step)])
        ax.yaxis.set_minor_locator(MultipleLocator(scale * pktgen_minor_step))
        ax.grid(visible=False, axis="x")
        ax.tick_params(axis="x", length=0)

    fig.supylabel(f"Throughput ({unit})", fontsize=plt.rcParams["axes.labelsize"])
    tg_ax.set_xlabel("Packet size (B)")

    draw_bars(pktgen_ax, tg_ax, pktgen, tg_egress, 0.5, 0.4, capsize, labelled=True)

    tg_ax.set_xticks(np.arange(len(pkt_sizes)), [str(pkt_size) for pkt_size in pkt_sizes])

    for ax in (pktgen_ax, tg_ax):
        ax.legend(
            loc=legend_loc,
            ncols=2,
            fontsize=7,
            handlelength=1.2,
            handletextpad=0.4,
            columnspacing=0.8,
            labelspacing=0.15,
            borderpad=0.15,
            borderaxespad=0.15,
        )

    fig.set_size_inches(width, height * 0.95)

    fig_file_pdf = Path(file)
    print("-> ", fig_file_pdf)
    plt.savefig(str(fig_file_pdf), bbox_inches="tight", pad_inches=0)


def gbps(data: dict[int, Data]) -> Tuple[Rates, Rates]:
    pktgen = [(d.pktgen_bps[0] / 1e9, d.pktgen_bps[1] / 1e9) for d in data.values()]
    tg_egress = [(d.dut_ingress_bps[0] / 1e9, d.dut_ingress_bps[1] / 1e9) for d in data.values()]
    return pktgen, tg_egress


def mpps(data: dict[int, Data]) -> Tuple[Rates, Rates]:
    pktgen = [(d.pktgen_pps[0] / 1e6, d.pktgen_pps[1] / 1e6) for d in data.values()]
    tg_egress = [(d.dut_ingress_pps[0] / 1e6, d.dut_ingress_pps[1] / 1e6) for d in data.values()]
    return pktgen, tg_egress


def plot_bps(data: dict[int, Data], file: Path):
    plot(*gbps(data), list(data.keys()), "Gbps", 50, "upper left", file)


def plot_pps(data: dict[int, Data], file: Path):
    plot(*mpps(data), list(data.keys()), "Mpps", 40, "upper right", file)


def plot_pps_and_bps(data: dict[int, Data], file: Path):
    """Draws the packet rates and the bit rates side by side, the DPDK TG above the Tofino TG."""
    fig, axes = plt.subplots(2, 2, sharex=True, constrained_layout=True)
    fig.get_layout_engine().set(wspace=0.08, hspace=0, h_pad=0.015)

    label_size = plt.rcParams["axes.labelsize"]
    pkt_sizes = [str(pkt_size) for pkt_size in data.keys()]

    # (title, rates, DPDK TG axis maximum and major step, Tofino TG axis maximum and major step)
    columns = [
        ("Packet rate (Mpps)", mpps(data), (120, 40), (3600, 1200)),
        ("Bit rate (Gbps)", gbps(data), (120, 40), (3200, 800)),
    ]

    for column, (title, (pktgen, tg_egress), pktgen_y_axis, tg_y_axis) in enumerate(columns):
        pktgen_ax, tg_ax = axes[0][column], axes[1][column]

        set_y_axis(pktgen_ax, *pktgen_y_axis)
        set_y_axis(tg_ax, *tg_y_axis)

        draw_bars(pktgen_ax, tg_ax, pktgen, tg_egress, 0.6, 0.42, 1.2, labelled=column == 0)

        pktgen_ax.set_title(title, fontsize=label_size, pad=3)
        tg_ax.set_xticks(np.arange(len(pkt_sizes)), pkt_sizes, rotation=45, ha="right", rotation_mode="anchor")

    fig.supxlabel("Packet size (B)", fontsize=label_size)
    fig.legend(loc="upper center", bbox_to_anchor=(0.5, 1.153), ncols=3, columnspacing=0.6, handlelength=1.2, handletextpad=0.4)
    fig.set_size_inches(width, width * 0.5)

    fig_file_pdf = Path(file)
    print("-> ", fig_file_pdf)
    plt.savefig(str(fig_file_pdf), bbox_inches="tight", pad_inches=0.01)


def main():
    tg_data = parse_data_file(TG_DATA_FILE)
    plot_bps(tg_data, TG_BPS_OUTPUT_FILE)
    plot_pps(tg_data, TG_PPS_OUTPUT_FILE)
    plot_pps_and_bps(tg_data, TG_PPS_AND_BPS_OUTPUT_FILE)

    # ta_data = parse_data_file(TA_DATA_FILE)
    # plot_bps(ta_data, TA_BPS_OUTPUT_FILE)
    # plot_pps(ta_data, TA_PPS_OUTPUT_FILE)


if __name__ == "__main__":
    main()
