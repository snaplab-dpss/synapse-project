#!/usr/bin/env python3

import os

from pathlib import Path
from argparse import ArgumentParser
from itertools import product
from statistics import mean, stdev
from prettytable import PrettyTable

from util.tofino_resource_parser import calculate_lines_of_p4_code, parse_tofino_resources_file, Resources
from util.tput_eval_data import EvalDataKey
from util.nfs import NF_ORDER

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PROJECT_DIR = (CURRENT_DIR / ".." / "..").resolve()

SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"
NETCACHE_DIR = PROJECT_DIR / "tofino" / "experts" / "netcache" / "p4"
SWITCHAROO_DIR = PROJECT_DIR / "tofino" / "experts" / "switcharoo" / "p4"
HYPERLOGLOG_DIR = PROJECT_DIR / "tofino" / "experts" / "hyperloglog" / "p4"
SMARTCOOKIE_DIR = PROJECT_DIR / "tofino" / "experts" / "smartcookie" / "p4"
META4_DIR = PROJECT_DIR / "tofino" / "experts" / "meta4" / "p4"
NETBEACON_DIR = PROJECT_DIR / "tofino" / "experts" / "netbeacon" / "p4"
HORUSEYE_DIR = PROJECT_DIR / "tofino" / "experts" / "horuseye" / "p4"

TARGET_NFS = NF_ORDER

# Table labels; NFs missing from this map are shown as their upper-cased name.
NF_LABELS = {"pol": "Pol", "hyperloglog": "HLL", "smartcookie": "SC", "meta4": "M4", "netbeacon": "NB", "horuseye": "HE"}

DEFAULT_TOTAL_FLOWS = [40_000]
DEFAULT_CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
DEFAULT_ZIPF_PARAMS = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0, 1.2]


def whole_number_to_label(n: int) -> str:
    if n < 1e3:
        return f"{n}"
    elif n < 1e6:
        return f"{int(round(n / 1e3, 2))}K"
    elif n < 1e9:
        return f"{int(round(n / 1e6, 2))}M"
    elif n < 1e12:
        return f"{int(round(n / 1e9, 2))}G"
    else:
        return f"{int(round(n / 1e12, 2))}T"


def build_synapse_nf_name(nf: str, total_flows: int, churn: int, zipf: float) -> str:
    dist = f"{'unif' if zipf == 0.0 else 'zipf'}{str(int(zipf) if int(zipf) == zipf else zipf).replace('.', '_') if zipf != 0.0 else ''}"
    heuristic = "max-tput"
    return f"{nf}-f{total_flows}-c{churn}-{dist}-h{heuristic}"


def build_resources_latex_table(avg_resources_per_nf: dict[str, tuple[Resources, Resources]], avg_loc_per_nf: dict[str, tuple[float, float]]) -> str:
    prefix = r"""
\begin{tabular}{l*{5}{r@{\,}l}}
\toprule
& \multicolumn{2}{c}{\textbf{P4}} & \multicolumn{2}{c}{\textbf{Stages}} & \multicolumn{2}{c}{\textbf{SRAM}} & \multicolumn{2}{c}{\textbf{VLIW}} & \multicolumn{2}{c}{\textbf{All}} \\
\cmidrule(r){2-3} \cmidrule(r){4-11}
& \multicolumn{2}{c}{\scriptsize \textit{(LoC)}} & \multicolumn{8}{c@{}}{\scriptsize \textit{(\%)}} \\
\midrule
"""

    rows = []

    for nf in avg_resources_per_nf.keys():
        assert nf in avg_loc_per_nf, f"NF {nf} missing in loc data!"
        avg_resources, stdev_resources = avg_resources_per_nf[nf]
        avg_loc, stdev_loc = avg_loc_per_nf[nf]

        columns = [
            NF_LABELS.get(nf, nf.upper()),
            f"\\tvalue{{{avg_loc}}}{{{stdev_loc}}}",
            f"\\tvalue{{{100*avg_resources.stages:.1f}}}{{{100*stdev_resources.stages:.1f}}}",
            f"\\tvalue{{{100*avg_resources.sram:.1f}}}{{{100*stdev_resources.sram:.1f}}}",
            f"\\tvalue{{{100*avg_resources.vliw:.1f}}}{{{100*stdev_resources.vliw:.1f}}}",
            f"\\tvalue{{{100*avg_resources.all_resources:.1f}}}{{{100*stdev_resources.all_resources:.1f}}}",
        ]

        row = " & ".join(columns) + r" \\"
        rows.append(row)

    content = "\n".join(rows)

    suffix = r"""
\bottomrule
\end{tabular}
"""

    return prefix + content + suffix


def build_stages_over_churn_latex_table(resources_per_nf_per_key: dict[str, dict[EvalDataKey, Resources]]) -> str:
    churns = sorted(list(set([key.churn for nf_dict in resources_per_nf_per_key.values() for key in nf_dict.keys()])))
    prefix = (
        r"""
\begin{tabular}{l"""
        + "c" * len(churns)
        + r"""}
\toprule
"""
        + "& "
        + " & ".join([f"{whole_number_to_label(c)}fpm" for c in churns])
        + r""" \\
\midrule
"""
    )

    rows = []

    for nf in resources_per_nf_per_key.keys():
        row_elems = [NF_LABELS.get(nf, nf.upper())]
        for c in churns:
            vals = []
            for key in resources_per_nf_per_key[nf].keys():
                if key.churn == c:
                    res = resources_per_nf_per_key[nf][key]
                    vals.append(res.stages)
            avg_val = mean(vals)
            stdev_val = stdev(vals) if len(vals) > 1 else 0
            row_elems.append(f"\\evalue{{{100*avg_val:.1f}}}{{{100*stdev_val:.1f}}}")
        row = " & ".join(row_elems) + r" \\"
        rows.append(row)

    content = "\n".join(rows)

    suffix = r"""
\bottomrule
\end{tabular}
"""

    return prefix + content + suffix


# Columns of the manual-comparison tables, in the order they are printed.
COMPARISON_RESOURCES = ["stages", "sram", "vliw", "all_resources"]

# One row is either a single design (a plain Resources) or synapse's average over the
# synthesized solutions (an average/stdev pair, rendered with its deviation).
ComparisonRow = tuple[str, Resources | tuple[Resources, Resources]]

COMPARISON_HEADER = r"""& \multicolumn{2}{c}{\textbf{Stages}} & \multicolumn{2}{c}{\textbf{SRAM}} & \multicolumn{2}{c}{\textbf{VLIW}} & \multicolumn{2}{c}{\textbf{All}} \\
\midrule
"""

COMPARISON_SUFFIX = r"""
\bottomrule
\end{tabular}
"""


def build_comparison_columns(resources: Resources | tuple[Resources, Resources]) -> list[str]:
    if isinstance(resources, tuple):
        avg_resources, stdev_resources = resources
        return [f"\\tvalue{{{100*getattr(avg_resources, r):.1f}\\%}}{{{100*getattr(stdev_resources, r):.1f}}}" for r in COMPARISON_RESOURCES]
    return [f"\\tsingle{{{100*getattr(resources, r):.1f}\\%}}" for r in COMPARISON_RESOURCES]


def build_manual_comparison_latex_table(rows: list[ComparisonRow]) -> str:
    prefix = "\n" + r"\begin{tabular}{l*{4}{r@{\,}l}}" + "\n" + r"\toprule" + "\n" + COMPARISON_HEADER

    latex_rows = [" & ".join([label] + build_comparison_columns(resources)) + r" \\" for label, resources in rows]

    return prefix + "\n".join(latex_rows) + COMPARISON_SUFFIX


def build_merged_comparison_latex_table(groups: list[tuple[str, list[ComparisonRow]]]) -> str:
    prefix = "\n" + r"\begin{tabular}{@{}ll*{4}{r@{\,}l}@{}}" + "\n" + r"\toprule" + "\n" + r"\textbf{NF} & \textbf{System} " + COMPARISON_HEADER

    latex_groups = []

    for nf, rows in groups:
        # The NF spans the group, so it only labels the first of its rows.
        latex_rows = [" & ".join([nf if i == 0 else "", label] + build_comparison_columns(resources)) + r" \\" for i, (label, resources) in enumerate(rows)]
        latex_groups.append("\n".join(latex_rows))

    return prefix + "\n\\midrule\n".join(latex_groups) + COMPARISON_SUFFIX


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
    Path.mkdir(NETCACHE_DIR, exist_ok=True)
    Path.mkdir(SWITCHAROO_DIR, exist_ok=True)

    resources_per_nf = {nf: [] for nf in args.nfs}
    loc_per_nf = {nf: [] for nf in args.nfs}
    resources_per_nf_per_key: dict[str, dict[EvalDataKey, Resources]] = {nf: {} for nf in args.nfs}

    for nf in args.nfs:
        for total_flows, churn, zipf in product(args.total_flows, args.churns, args.zipf_params):
            nf_name = build_synapse_nf_name(nf, total_flows, churn, zipf)

            p4_file = SYNTHESIZED_DIR / f"{nf_name}.p4"
            resources_file = SYNTHESIZED_DIR / f"{nf_name}-resources.txt"

            assert p4_file.exists(), f"Synthesized P4 file {p4_file} does not exist!"
            assert resources_file.exists(), f"Synthesized resources file {resources_file} does not exist!"

            resources = parse_tofino_resources_file(resources_file)
            loc = calculate_lines_of_p4_code(p4_file)

            resources_per_nf[nf].append(resources)
            loc_per_nf[nf].append(loc)

            key = EvalDataKey(skew=zipf, churn=churn)
            resources_per_nf_per_key[nf][key] = resources

    avg_resources_per_nf = {}
    avg_loc_per_nf = {}

    for nf in args.nfs:
        avg_resources = Resources(
            stages=mean([r.stages for r in resources_per_nf[nf]]),
            sram=mean([r.sram for r in resources_per_nf[nf]]),
            vliw=mean([r.vliw for r in resources_per_nf[nf]]),
            match_xbar=mean([r.match_xbar for r in resources_per_nf[nf]]),
            logical_table_ids=mean([r.logical_table_ids for r in resources_per_nf[nf]]),
            all_resources=mean([r.all_resources for r in resources_per_nf[nf]]),
        )

        stdev_resources = Resources(
            stages=stdev([r.stages for r in resources_per_nf[nf]]),
            sram=stdev([r.sram for r in resources_per_nf[nf]]),
            vliw=stdev([r.vliw for r in resources_per_nf[nf]]),
            match_xbar=stdev([r.match_xbar for r in resources_per_nf[nf]]),
            logical_table_ids=stdev([r.logical_table_ids for r in resources_per_nf[nf]]),
            all_resources=stdev([r.all_resources for r in resources_per_nf[nf]]),
        )

        avg_loc = int(mean(loc_per_nf[nf]))
        stdev_loc = int(stdev(loc_per_nf[nf]))

        avg_resources_per_nf[nf] = (avg_resources, stdev_resources)
        avg_loc_per_nf[nf] = (avg_loc, stdev_loc)

        total_avg = avg_resources.get_total_avg()
        total_stddev = avg_resources.get_total_stddev()

    table = PrettyTable()
    table.field_names = ["NF", "LoC", "Stages (%)", "SRAM (%)", "VLIW (%)", "Match Xbar (%)", "Logical Table IDs (%)", "Average (%)"]
    for nf in args.nfs:
        avg_resources, stdev_resources = avg_resources_per_nf[nf]
        avg_loc, stdev_loc = avg_loc_per_nf[nf]
        table.add_row(
            [
                NF_LABELS.get(nf, nf),
                f"{avg_loc} ± {stdev_loc}",
                f"{100*avg_resources.stages:4.1f} ± {100*stdev_resources.stages:4.1f}",
                f"{100*avg_resources.sram:4.1f} ± {100*stdev_resources.sram:4.1f}",
                f"{100*avg_resources.vliw:4.1f} ± {100*stdev_resources.vliw:4.1f}",
                f"{100*avg_resources.match_xbar:4.1f} ± {100*stdev_resources.match_xbar:4.1f}",
                f"{100*avg_resources.logical_table_ids:4.1f} ± {100*stdev_resources.logical_table_ids:4.1f}",
                f"{100*avg_resources.get_total_avg():4.1f} ± {100*avg_resources.get_total_stddev():4.1f}",
            ]
        )
    print(table)

    table2 = PrettyTable()
    table2.field_names = ["NF"] + [f"{c:,}fpm" for c in args.churns]
    for nf in args.nfs:
        row = []
        for c in args.churns:
            vals = []
            for s in args.zipf_params:
                key = EvalDataKey(skew=s, churn=c)
                res = resources_per_nf_per_key[nf][key]
                vals.append(res.stages)
            avg_val = mean(vals)
            stdev_val = stdev(vals) if len(vals) > 1 else 0
            row.append(f"{100*avg_val:4.1f} ± {100*stdev_val:4.1f}")
        table2.add_row([NF_LABELS.get(nf, nf)] + row)
    print(table2)

    table3 = PrettyTable()
    table3.field_names = ["NF"] + [f"s={c:,}" for c in args.zipf_params]
    for nf in args.nfs:
        row = []
        for s in args.zipf_params:
            vals = []
            for c in args.churns:
                key = EvalDataKey(skew=s, churn=c)
                res = resources_per_nf_per_key[nf][key]
                vals.append(res.stages)
            avg_val = mean(vals)
            stdev_val = stdev(vals) if len(vals) > 1 else 0
            row.append(f"{100*avg_val:4.1f} ± {100*stdev_val:4.1f}")
        table3.add_row([NF_LABELS.get(nf, nf)] + row)
    print(table3)

    latex_table = build_resources_latex_table(avg_resources_per_nf, avg_loc_per_nf)
    print(latex_table)

    latex_table2 = build_stages_over_churn_latex_table(resources_per_nf_per_key)
    print(latex_table2)

    netcache_resources_file = NETCACHE_DIR / "netcache-resources.txt"
    switcharoo_resources_file = SWITCHAROO_DIR / "switcharoo-resources.txt"
    hyperloglog_resources_file = HYPERLOGLOG_DIR / "hyperloglog-resources.txt"
    gallium_kvs_resources_file = SYNTHESIZED_DIR / "gallium-kvs-resources.txt"
    gallium_hyperloglog_resources_file = SYNTHESIZED_DIR / "gallium-hyperloglog-resources.txt"
    smartcookie_resources_file = SMARTCOOKIE_DIR / "smartcookie-resources.txt"
    gallium_smartcookie_resources_file = SYNTHESIZED_DIR / "gallium-smartcookie-resources.txt"
    meta4_resources_file = META4_DIR / "meta4-resources.txt"
    gallium_meta4_resources_file = SYNTHESIZED_DIR / "gallium-meta4-resources.txt"
    netbeacon_resources_file = NETBEACON_DIR / "netbeacon-resources.txt"
    gallium_netbeacon_resources_file = SYNTHESIZED_DIR / "gallium-netbeacon-resources.txt"
    horuseye_resources_file = HORUSEYE_DIR / "horuseye-resources.txt"
    gallium_horuseye_resources_file = SYNTHESIZED_DIR / "gallium-horuseye-resources.txt"

    comparison_groups: list[tuple[str, list[ComparisonRow]]] = []

    if "kvs" in args.nfs:
        assert netcache_resources_file.exists(), f"Synthesized resources file {netcache_resources_file} does not exist!"
        assert switcharoo_resources_file.exists(), f"Synthesized resources file {switcharoo_resources_file} does not exist!"
        assert gallium_kvs_resources_file.exists(), f"Synthesized resources file {gallium_kvs_resources_file} does not exist!"

        kvs_rows: list[ComparisonRow] = [
            ("NetCache", parse_tofino_resources_file(netcache_resources_file)),
            ("Switcharoo", parse_tofino_resources_file(switcharoo_resources_file)),
            ("Gallium", parse_tofino_resources_file(gallium_kvs_resources_file)),
            ("Tessera", avg_resources_per_nf["kvs"]),
        ]

        comparison_groups.append((NF_LABELS.get("kvs", "kvs".upper()), kvs_rows))
        print(build_manual_comparison_latex_table(kvs_rows))

    if "hyperloglog" in args.nfs:
        assert hyperloglog_resources_file.exists(), f"Synthesized resources file {hyperloglog_resources_file} does not exist!"
        assert gallium_hyperloglog_resources_file.exists(), f"Synthesized resources file {gallium_hyperloglog_resources_file} does not exist!"

        hyperloglog_rows: list[ComparisonRow] = [
            ("BeauCoup", parse_tofino_resources_file(hyperloglog_resources_file)),
            ("Gallium", parse_tofino_resources_file(gallium_hyperloglog_resources_file)),
            ("Tessera", avg_resources_per_nf["hyperloglog"]),
        ]

        comparison_groups.append((NF_LABELS.get("hyperloglog", "hyperloglog".upper()), hyperloglog_rows))
        print(build_manual_comparison_latex_table(hyperloglog_rows))

    if "smartcookie" in args.nfs:
        assert smartcookie_resources_file.exists(), f"Synthesized resources file {smartcookie_resources_file} does not exist!"
        assert gallium_smartcookie_resources_file.exists(), f"Synthesized resources file {gallium_smartcookie_resources_file} does not exist!"

        smartcookie_rows: list[ComparisonRow] = [
            ("SmartCookie", parse_tofino_resources_file(smartcookie_resources_file)),
            ("Gallium", parse_tofino_resources_file(gallium_smartcookie_resources_file)),
            ("Tessera", avg_resources_per_nf["smartcookie"]),
        ]

        comparison_groups.append((NF_LABELS.get("smartcookie", "smartcookie".upper()), smartcookie_rows))
        print(build_manual_comparison_latex_table(smartcookie_rows))

    if "meta4" in args.nfs:
        assert meta4_resources_file.exists(), f"Synthesized resources file {meta4_resources_file} does not exist!"
        assert gallium_meta4_resources_file.exists(), f"Synthesized resources file {gallium_meta4_resources_file} does not exist!"

        meta4_rows: list[ComparisonRow] = [
            ("Meta4", parse_tofino_resources_file(meta4_resources_file)),
            ("Gallium", parse_tofino_resources_file(gallium_meta4_resources_file)),
            ("Tessera", avg_resources_per_nf["meta4"]),
        ]

        comparison_groups.append((NF_LABELS.get("meta4", "meta4".upper()), meta4_rows))
        print(build_manual_comparison_latex_table(meta4_rows))

    if "netbeacon" in args.nfs:
        assert netbeacon_resources_file.exists(), f"Synthesized resources file {netbeacon_resources_file} does not exist!"
        assert gallium_netbeacon_resources_file.exists(), f"Synthesized resources file {gallium_netbeacon_resources_file} does not exist!"

        netbeacon_rows: list[ComparisonRow] = [
            ("NetBeacon", parse_tofino_resources_file(netbeacon_resources_file)),
            ("Gallium", parse_tofino_resources_file(gallium_netbeacon_resources_file)),
            ("Tessera", avg_resources_per_nf["netbeacon"]),
        ]

        comparison_groups.append((NF_LABELS.get("netbeacon", "netbeacon".upper()), netbeacon_rows))
        print(build_manual_comparison_latex_table(netbeacon_rows))

    if "horuseye" in args.nfs:
        assert horuseye_resources_file.exists(), f"Synthesized resources file {horuseye_resources_file} does not exist!"
        assert gallium_horuseye_resources_file.exists(), f"Synthesized resources file {gallium_horuseye_resources_file} does not exist!"

        horuseye_rows: list[ComparisonRow] = [
            ("HorusEye", parse_tofino_resources_file(horuseye_resources_file)),
            ("Gallium", parse_tofino_resources_file(gallium_horuseye_resources_file)),
            ("Tessera", avg_resources_per_nf["horuseye"]),
        ]

        comparison_groups.append((NF_LABELS.get("horuseye", "horuseye".upper()), horuseye_rows))
        print(build_manual_comparison_latex_table(horuseye_rows))

    if comparison_groups:
        print(build_merged_comparison_latex_table(comparison_groups))
