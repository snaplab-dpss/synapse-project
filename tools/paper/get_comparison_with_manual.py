#!/usr/bin/env python3
"""Throughput and resources of Tessera's and Gallium's solutions relative to the expert-crafted ones.

At each workload the baseline is the expert with the highest throughput there (KVS has two experts,
NetCache and Switcharoo; the other NFs one). Throughput ratios are averaged over the workloads every
system was measured on; resource ratios compare against that same per-workload baseline.
"""

import os

from dataclasses import dataclass
from pathlib import Path
from statistics import mean

from tput_eval_data import parse_tput_eval_data_file, EvalDataKey, EvalDataValues
from tofino_resource_parser import parse_tofino_resources_file, Resources

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PROJECT_DIR = (CURRENT_DIR / ".." / "..").resolve()
DATA_DIR = PROJECT_DIR / "eval" / "data"
SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"
TOFINO_DIR = PROJECT_DIR / "tofino"

TOTAL_FLOWS = 40_000

# The KVS figure in the paper uses Internet-like skew only.
KVS_PAPER_SKEW = 1.2


@dataclass(frozen=True)
class Expert:
    name: str
    tput_file: Path
    resources_file: Path


@dataclass(frozen=True)
class ExpertNF:
    label: str
    nf: str
    experts: list[Expert]


EXPERT_NFS = [
    ExpertNF(
        "KVS",
        "kvs",
        [
            Expert("NetCache", DATA_DIR / "tput_netcache.csv", TOFINO_DIR / "netcache" / "p4" / "netcache-resources.txt"),
            Expert("Switcharoo", DATA_DIR / "tput_switcharoo.csv", TOFINO_DIR / "switcharoo" / "p4" / "switcharoo-resources.txt"),
        ],
    ),
    ExpertNF("HLL", "hyperloglog", [Expert("BeauCoup", DATA_DIR / "tput_hyperloglog.csv", TOFINO_DIR / "hyperloglog" / "p4" / "hyperloglog-resources.txt")]),
    ExpertNF("SC", "smartcookie", [Expert("SmartCookie", DATA_DIR / "tput_smartcookie.csv", TOFINO_DIR / "smartcookie" / "p4" / "smartcookie-resources.txt")]),
    ExpertNF("M4", "meta4", [Expert("Meta4", DATA_DIR / "tput_meta4.csv", TOFINO_DIR / "meta4" / "p4" / "meta4-resources.txt")]),
]


def build_synapse_nf_name(nf: str, total_flows: int, churn: int, zipf: float) -> str:
    dist = f"{'unif' if zipf == 0.0 else 'zipf'}{str(int(zipf) if int(zipf) == zipf else zipf).replace('.', '_') if zipf != 0.0 else ''}"
    heuristic = "max-tput"
    return f"{nf}-f{total_flows}-c{churn}-{dist}-h{heuristic}"


def load_resources(file: Path) -> Resources:
    assert file.exists(), f"Resources file {file} does not exist!"
    return parse_tofino_resources_file(file)


@dataclass
class Comparison:
    tessera_tput: list[float]
    gallium_tput: list[float]
    tessera_resources: list[Resources]
    gallium_resources: list[Resources]
    baselines: dict[str, int]
    skipped: int


def compare(expert_nf: ExpertNF, keys_filter=lambda key: True) -> Comparison:
    tessera_data = parse_tput_eval_data_file(DATA_DIR / f"tput_synapse_{expert_nf.nf}.csv")
    gallium_data = parse_tput_eval_data_file(DATA_DIR / f"tput_gallium_{expert_nf.nf}.csv")
    gallium_resources = load_resources(SYNTHESIZED_DIR / f"gallium-{expert_nf.nf}-resources.txt")

    expert_data: dict[str, dict[EvalDataKey, EvalDataValues]] = {e.name: parse_tput_eval_data_file(e.tput_file) for e in expert_nf.experts}
    expert_resources = {e.name: load_resources(e.resources_file) for e in expert_nf.experts}

    keys = set(tessera_data) & set(gallium_data)
    for data in expert_data.values():
        keys &= set(data)

    comparison = Comparison([], [], [], [], {e.name: 0 for e in expert_nf.experts}, 0)

    for key in sorted(filter(keys_filter, keys), key=lambda k: (k.skew, k.churn)):
        expert_pps = {name: data[key].get_avg_pps()[0] for name, data in expert_data.items()}
        baseline = max(expert_pps, key=lambda name: expert_pps[name])

        if expert_pps[baseline] == 0:
            comparison.skipped += 1
            continue

        tessera_resources = load_resources(SYNTHESIZED_DIR / f"{build_synapse_nf_name(expert_nf.nf, TOTAL_FLOWS, key.churn, key.skew)}-resources.txt")

        comparison.baselines[baseline] += 1
        comparison.tessera_tput.append(tessera_data[key].get_avg_pps()[0] / expert_pps[baseline])
        comparison.gallium_tput.append(gallium_data[key].get_avg_pps()[0] / expert_pps[baseline])
        comparison.tessera_resources.append(tessera_resources.compare_to(expert_resources[baseline]))
        comparison.gallium_resources.append(gallium_resources.compare_to(expert_resources[baseline]))

    return comparison


def report(label: str, comparison: Comparison) -> None:
    baselines = ", ".join(f"{name} {count}" for name, count in comparison.baselines.items())
    print(f"=== {label}: {len(comparison.tessera_tput)} workloads (baseline: {baselines}; {comparison.skipped} skipped, no expert throughput)")

    if not comparison.tessera_tput:
        return

    for system, tput, resources in [
        ("Tessera", comparison.tessera_tput, comparison.tessera_resources),
        ("Gallium", comparison.gallium_tput, comparison.gallium_resources),
    ]:
        avg_resources = Resources.average(resources)
        print(f"{system}: tput {mean(tput):.2f} of the expert ({min(tput):.2f}-{max(tput):.2f})")
        print(f"{system}: resources {avg_resources} ({avg_resources.get_total_geometric_mean():.2f})")

    print()


def main():
    for expert_nf in EXPERT_NFS:
        report(expert_nf.label, compare(expert_nf))

        if expert_nf.nf == "kvs":
            report(f"{expert_nf.label} s={KVS_PAPER_SKEW}", compare(expert_nf, lambda key: key.skew == KVS_PAPER_SKEW))


if __name__ == "__main__":
    main()
