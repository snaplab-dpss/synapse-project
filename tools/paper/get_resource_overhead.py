#!/usr/bin/env python3
"""Resource overhead of Tessera's solutions over the expert-crafted ones, over every resource on the switch
and over pipeline stages alone.

A resource's utilization is its fraction of the whole switch (bf-p4c's per-stage occupancy averaged over
all stages). "All resources" is the mean utilization over every resource type bf-p4c reports. The overhead
is how much more of the switch Tessera uses, in percentage points of the switch's total: Tessera's
utilization minus the expert's; for stages, in number of stages. Tessera's figures average its solutions over all workloads; for
an NF with several experts (KVS), each workload is compared against the expert with the highest throughput
there.
"""

from dataclasses import dataclass
from itertools import product
from pathlib import Path
from statistics import mean

from prettytable import PrettyTable

from get_comparison_with_manual import EXPERT_NFS, DATA_DIR, SYNTHESIZED_DIR, TOFINO_DIR, TOTAL_FLOWS, Expert, ExpertNF, build_synapse_nf_name
from tofino_resource_parser import MAX_STAGES, RESOURCES_COLUMNS, parse_tofino_resource_utilization
from tput_eval_data import parse_tput_eval_data_file

CHURNS_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
ZIPF_PARAMS = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0, 1.2]

ALL_RESOURCES = RESOURCES_COLUMNS[1:]

NFS = EXPERT_NFS + [
    ExpertNF("NB", "netbeacon", [Expert("NetBeacon", DATA_DIR / "tput_netbeacon.csv", TOFINO_DIR / "netbeacon" / "p4" / "netbeacon-resources.txt")]),
]


@dataclass
class Footprint:
    all_resources: float
    stages: float


def footprint(utilization: dict[str, float]) -> Footprint:
    return Footprint(mean(utilization[r] for r in ALL_RESOURCES), utilization["Stages"])


def baseline_expert(expert_nf: ExpertNF, churn: int, zipf: float) -> Expert:
    if len(expert_nf.experts) == 1:
        return expert_nf.experts[0]

    def pps(expert: Expert) -> int:
        data = parse_tput_eval_data_file(expert.tput_file)
        return max((v.get_avg_pps()[0] for k, v in data.items() if k.churn == churn and k.skew == zipf), default=0)

    return max(expert_nf.experts, key=pps)


def overheads(expert_nf: ExpertNF) -> tuple[Footprint, Footprint]:
    tessera, expert = [], []
    for churn, zipf in product(CHURNS_FPM, ZIPF_PARAMS):
        resources_file = SYNTHESIZED_DIR / f"{build_synapse_nf_name(expert_nf.nf, TOTAL_FLOWS, churn, zipf)}-resources.txt"
        tessera.append(footprint(parse_tofino_resource_utilization(resources_file)))
        expert.append(footprint(parse_tofino_resource_utilization(baseline_expert(expert_nf, churn, zipf).resources_file)))

    def avg(footprints: list[Footprint]) -> Footprint:
        return Footprint(mean(f.all_resources for f in footprints), mean(f.stages for f in footprints))

    return avg(tessera), avg(expert)


def main():
    table = PrettyTable()
    table.field_names = ["NF", "Tessera all", "Expert all", "Overhead all", "Tessera stages", "Expert stages", "Overhead stages"]
    table.align = "r"
    table.align["NF"] = "l"

    overhead_all, overhead_stages = [], []
    for expert_nf in NFS:
        tessera, expert = overheads(expert_nf)
        overhead_all.append(tessera.all_resources - expert.all_resources)
        overhead_stages.append((tessera.stages - expert.stages) * MAX_STAGES)
        table.add_row(
            [
                expert_nf.label,
                f"{100 * tessera.all_resources:.2f}%",
                f"{100 * expert.all_resources:.2f}%",
                f"{100 * overhead_all[-1]:+.2f} pts",
                f"{tessera.stages * MAX_STAGES:.1f}",
                f"{expert.stages * MAX_STAGES:.1f}",
                f"{overhead_stages[-1]:+.1f}",
            ]
        )

    table.add_row(["Average", "", "", f"{100 * mean(overhead_all):+.2f} pts", "", "", f"{mean(overhead_stages):+.1f}"])
    print(f"All resources = mean utilization over the {len(ALL_RESOURCES)} resource types bf-p4c reports; overhead in percentage points of the switch")
    print(table)


if __name__ == "__main__":
    main()
