#!/usr/bin/env python3

import os
import re

from dataclasses import dataclass
from pathlib import Path
from argparse import ArgumentParser
from itertools import product
from statistics import mean, stdev, median, quantiles
from prettytable import PrettyTable

from util.synapse_compilation_report import parse_synapse_compilation_report
from util.nfs import NF_ORDER

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PROJECT_DIR = (CURRENT_DIR / ".." / "..").resolve()

SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"
TARGET_NFS = NF_ORDER

# Table labels; NFs missing from this map are shown as their upper-cased name.
NF_LABELS = {"pol": "Pol", "hyperloglog": "HLL", "smartcookie": "SC", "meta4": "M4", "netbeacon": "NB", "horuseye": "HE"}

DEFAULT_TOTAL_FLOWS = [40_000]
DEFAULT_CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
DEFAULT_ZIPF_PARAMS = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0, 1.2]


@dataclass
class Microbench:
    log10_design_space: tuple[int, int] = (0, 0)
    steps: tuple[float, float] = (0, 0)
    compilation_times: tuple[int, int] = (0, 0)
    backtracks: tuple[int, int] = (0, 0)
    speculated: tuple[int, int] = (0, 0)
    instantiated: tuple[int, int] = (0, 0)
    phase1_speculations: tuple[int, int] = (0, 0)
    phase2_speculations: tuple[int, int] = (0, 0)
    time_per_speculation_us: tuple[float, tuple[float, float]] = (0.0, (0.0, 0.0))
    time_per_instantiation_us: tuple[float, tuple[float, float]] = (0.0, (0.0, 0.0))


def build_synapse_nf_name(nf: str, total_flows: int, churn: int, zipf: float) -> str:
    dist = f"{'unif' if zipf == 0.0 else 'zipf'}{str(int(zipf) if int(zipf) == zipf else zipf).replace('.', '_') if zipf != 0.0 else ''}"
    heuristic = "max-tput"
    return f"{nf}-f{total_flows}-c{churn}-{dist}-h{heuristic}"


def multiline_latex_cell(lines: list[str]) -> str:
    content = r"\\ ".join(lines)
    return r"\begin{tabular}[c]{@{}c@{}}" + content + r"\end{tabular}"


THOUSANDS = r"$\times10^3$"


# A count in thousands, as the columns whose unit is THOUSANDS print it: whole thousands from ten
# thousand up, one decimal below, so that small means and deviations keep a digit.
def in_thousands(n: float) -> str:
    k = n / 1000
    return f"{k:,.0f}" if k >= 10 else f"{k:.1f}"


# The nodes of the NF's BDD as synapse receives it (bdds/<nf>.bdd), one line each in its Nodes
# section. Not the search's own BDD, which it reorders and changes as it goes.
def bdd_nodes(nf: str) -> int:
    text = (PROJECT_DIR / "bdds" / f"{nf}.bdd").read_text()
    nodes = text.split(";; -- Nodes --", 1)[1].split("\n;;", 1)[0]
    return sum(1 for line in nodes.splitlines() if re.match(r"\d+:\(", line))


def right_aligned(numbers: list[str]) -> list[str]:
    width = max(len(n) for n in numbers)
    return [(r"\phantom{" + "0" * (width - len(n)) + "}" if len(n) < width else "") + n for n in numbers]


def unit_header(unit: str, columns: int = 2) -> str:
    return rf"\multicolumn{{{columns}}}{{c}}{{\scriptsize \textit{{(" + unit + ")}}"


def two_column_header(lines: list[str]) -> str:
    return r"\multicolumn{2}{c}{" + multiline_latex_cell(lines) + "}"


def build_latex_table(microbench_per_nf: dict[str, Microbench]) -> str:
    # Stretched to the page: the space between metrics grows to fill \textwidth, while each value
    # stays a thin space away from its spread (r@{\,}l pairs, with no stretch inside them).
    fill = r"@{\extracolsep{\fill}}"
    pair = r"r@{\extracolsep{0pt}\,}l" + fill
    spec = fill + "l" + fill + "c" + fill + "c" + fill + pair * 9 + "c"
    prefix = r"\begin{tabular*}{\textwidth}{" + spec + "}" + "\n"
    prefix += r"\toprule" + "\n"
    headers = [
        (1, [r"\textbf{BDD}", r"\textbf{Nodes}"]),
        (1, [r"\textbf{Reach.}", r"\textbf{S.S.}"]),
        (2, [r"\textbf{Search}", r"\textbf{Steps}"]),
        (2, [r"\textbf{Back-}", r"\textbf{tracks}"]),
        (2, [r"\textbf{Total}", r"\textbf{Time}"]),
        (2, [r"\textbf{Spec.}", r"\textbf{S.S.}"]),
        (2, [r"\textbf{Comm.}", r"\textbf{S.S.}"]),
        (2, [r"\textbf{Local}", r"\textbf{Spec.}"]),
        (2, [r"\textbf{Recur.}", r"\textbf{Spec.}"]),
        (2, [r"\textbf{Spec.}", r"\textbf{Time}"]),
        (1, [r"\textbf{Commit}", r"\textbf{Time}"]),
    ]
    for columns, lines in headers:
        prefix += r"& " + (two_column_header(lines) if columns == 2 else r"\multicolumn{1}{c}{" + multiline_latex_cell(lines) + "}")
    prefix += r"\\" + "\n"
    prefix += r"\cmidrule(r){3-3} \cmidrule(r){8-9} \cmidrule(r){10-11} \cmidrule(r){14-15} \cmidrule(r){18-19} \cmidrule(r){20-20}" + "\n"
    prefix += (
        r"& & " + unit_header(r"log$_{10}$", 1) + r" & \multicolumn{4}{c}{} & " + unit_header("s") + r" & " + unit_header(THOUSANDS)
        + r" & \multicolumn{2}{c}{} & " + unit_header(THOUSANDS) + r" & \multicolumn{2}{c}{} & " + unit_header(r"\textmu{}s") + r" & " + unit_header("ms", 1) + r" \\" + "\n"
    )
    prefix += r"\midrule" + "\n"

    # A centred column holding a single number: pad each number to the widest one's digits, so that
    # the block is centred and the numbers within it align on the right.
    bdd_column = right_aligned([f"{bdd_nodes(nf):,}" for nf in microbench_per_nf])
    design_space_column = right_aligned([f"{mb.log10_design_space[0]}" for mb in microbench_per_nf.values()])

    rows = []

    for row_index, (nf, mb) in enumerate(microbench_per_nf.items()):
        time_per_spec_us = mb.time_per_speculation_us
        time_per_commit_ms = (mb.time_per_instantiation_us[0] / 1000, (mb.time_per_instantiation_us[1][0] / 1000, mb.time_per_instantiation_us[1][1] / 1000))

        columns = [
            NF_LABELS.get(nf, nf.upper()),
            bdd_column[row_index],
            # The smallest over the NF's workloads: each search estimates its own space from the
            # choices it was offered, so the smallest is the one every search saw at least.
            design_space_column[row_index],
            f"\\tvalue{{{mb.steps[0]:,.0f}}}{{{mb.steps[1]:,.0f}}}",
            f"\\tvalue{{{mb.backtracks[0]:.1f}}}{{{mb.backtracks[1]:.1f}}}",
            f"\\tvalue{{{mb.compilation_times[0]:.0f}}}{{{mb.compilation_times[1]:.0f}}}",
            f"\\tvalue{{{in_thousands(mb.speculated[0])}}}{{{in_thousands(mb.speculated[1])}}}",
            f"\\tvalue{{{mb.instantiated[0]:,.0f}}}{{{mb.instantiated[1]:,.0f}}}",
            f"\\tvalue{{{in_thousands(mb.phase1_speculations[0])}}}{{{in_thousands(mb.phase1_speculations[1])}}}",
            f"\\tvalue{{{mb.phase2_speculations[0]:,.0f}}}{{{mb.phase2_speculations[1]:,.0f}}}",
            f"\\tvalued{{{time_per_spec_us[0]:,.0f}}}{{{time_per_spec_us[1][0]:,.0f}}}{{{time_per_spec_us[1][1]:,.0f}}}",
            # Every median here is one digit and a decimal, so one centred column aligns them; split in
            # two, the header's extra width would all go to the deviations and push the medians left.
            f"\\evalued{{{time_per_commit_ms[0]:,.1f}}}{{{time_per_commit_ms[1][0]:,.1f}}}{{{time_per_commit_ms[1][1]:,.1f}}}",
        ]

        row = " & ".join(columns) + r" \\"
        rows.append(row)

    content = "\n".join(rows)

    suffix = r"""
\bottomrule
\end{tabular*}
"""

    return prefix + content + suffix

def get_p5_p95(data: list[float | int]) -> tuple[float, float]:
    q = quantiles(data, n=100)
    p5 = q[5]
    p95 = q[95]
    return p5, p95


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

    log10_design_space_per_nf = {nf: [] for nf in args.nfs}
    steps_per_nf = {nf: [] for nf in args.nfs}
    compilation_times_per_nf = {nf: [] for nf in args.nfs}
    backtracks_per_nf = {nf: [] for nf in args.nfs}
    speculated_per_nf = {nf: [] for nf in args.nfs}
    instantiated_per_nf = {nf: [] for nf in args.nfs}
    phase1_speculations_per_nf = {nf: [] for nf in args.nfs}
    phase2_speculations_per_nf = {nf: [] for nf in args.nfs}
    time_per_speculation_per_nf = {nf: [] for nf in args.nfs}
    time_per_instantiation_per_nf = {nf: [] for nf in args.nfs}

    for nf in args.nfs:
        for total_flows, churn, zipf in product(args.total_flows, args.churns, args.zipf_params):
            nf_name = build_synapse_nf_name(nf, total_flows, churn, zipf)

            p4_file = SYNTHESIZED_DIR / f"{nf_name}.p4"
            synapse_compilation_report_file = SYNTHESIZED_DIR / f"{nf_name}.json"

            assert synapse_compilation_report_file.exists(), f"Synthesized synapse compilation report file {synapse_compilation_report_file} does not exist!"

            report = parse_synapse_compilation_report(synapse_compilation_report_file)
            log10_design_space_per_nf[nf].append(report.search_meta.log10_design_space)
            steps_per_nf[nf].append(report.search_meta.steps)
            compilation_times_per_nf[nf].append(report.search_meta.elapsed_time_seconds)
            backtracks_per_nf[nf].append(report.search_meta.backtracks)
            speculated_per_nf[nf].append(report.global_stats.num_speculated_modules)
            instantiated_per_nf[nf].append(report.global_stats.num_execution_plans_generated)
            phase1_speculations_per_nf[nf].append(report.global_stats.num_phase1_speculations)
            phase2_speculations_per_nf[nf].append(report.global_stats.num_phase2_speculations)
            time_per_speculation_per_nf[nf].append(report.global_stats.time_per_speculation_us)
            time_per_instantiation_per_nf[nf].append(report.global_stats.time_per_instantiation_us)

    data = {nf: Microbench() for nf in args.nfs}

    for nf in args.nfs:
        data[nf].log10_design_space = (min(log10_design_space_per_nf[nf]), max(log10_design_space_per_nf[nf]))
        data[nf].steps = (mean(steps_per_nf[nf]), stdev(steps_per_nf[nf]))
        data[nf].compilation_times = (mean(compilation_times_per_nf[nf]), stdev(compilation_times_per_nf[nf]))
        data[nf].backtracks = (mean(backtracks_per_nf[nf]), stdev(backtracks_per_nf[nf]))
        data[nf].speculated = (mean(speculated_per_nf[nf]), stdev(speculated_per_nf[nf]))
        data[nf].instantiated = (mean(instantiated_per_nf[nf]), stdev(instantiated_per_nf[nf]))
        data[nf].phase1_speculations = (mean(phase1_speculations_per_nf[nf]), stdev(phase1_speculations_per_nf[nf]))
        data[nf].phase2_speculations = (mean(phase2_speculations_per_nf[nf]), stdev(phase2_speculations_per_nf[nf]))
        data[nf].time_per_speculation_us = (median(time_per_speculation_per_nf[nf]), get_p5_p95(time_per_speculation_per_nf[nf]))
        data[nf].time_per_instantiation_us = (median(time_per_instantiation_per_nf[nf]), get_p5_p95(time_per_instantiation_per_nf[nf]))

    table = PrettyTable()
    table.field_names = [
        "NF",
        "Time (s)",
        # "Backtracks",
        "Speculated EPs",
        "Instantiated EPs",
        "Spec Phase 1",
        "Spec Phase 2",
        "Time per Speculation (us)",
        "Time per Instantiation (us)",
    ]
    table.align = "l"

    for nf in args.nfs:
        avg_phase2_speculations_rel = data[nf].phase2_speculations[0] / data[nf].phase1_speculations[0] if data[nf].phase1_speculations[0] > 0 else 0
        stdev_phase2_speculations_rel = data[nf].phase2_speculations[1] / data[nf].phase1_speculations[0] if data[nf].phase1_speculations[0] > 0 else 0

        table.add_row(
            [
                NF_LABELS.get(nf, nf.upper()),
                f"{data[nf].compilation_times[0]:,.0f} ± {data[nf].compilation_times[1]:,.0f}",
                # f"{avg_backtracks:,.0f} ± {stdev_backtracks:,.0f}",
                f"{data[nf].speculated[0]:,.0f} ± {data[nf].speculated[1]:,.0f}",
                f"{data[nf].instantiated[0]:,.0f} ± {data[nf].instantiated[1]:,.0f}",
                f"{data[nf].phase1_speculations[0]:,.0f} ± {data[nf].phase1_speculations[1]:,.0f}",
                f"{data[nf].phase2_speculations[0]:,.0f} ± {data[nf].phase2_speculations[1]:,.0f} ({100*avg_phase2_speculations_rel:.2f} ± {100*stdev_phase2_speculations_rel:.2f} %)",
                f"{data[nf].time_per_speculation_us[0]:,.0f} (p5={data[nf].time_per_speculation_us[1][0]:,.0f} p95={data[nf].time_per_speculation_us[1][1]:,.0f})",
                f"{data[nf].time_per_instantiation_us[0]:,.0f} (p5={data[nf].time_per_instantiation_us[1][0]:,.0f} p95={data[nf].time_per_instantiation_us[1][1]:,.0f})",
            ]
        )
    print(table)

    latex_table = build_latex_table(data)
    print(latex_table)
