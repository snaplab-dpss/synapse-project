"""The solutions in a directory of synapse's output, and what their reports say about them."""

import hashlib
import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

from paper.util.nfs import NF_LABELS, NF_ORDER
from paper.util.tofino_resource_parser import (
    parse_tofino_resource_utilization,
    parse_tofino_resources_file,
)

UTILIZATION_DIGITS = 6

FILES = {
    "p4": ".p4",
    "controller": ".cpp",
    "report": ".txt",
    "json": ".json",
    "resources": "-resources.txt",
    "ep": "-ep.dot",
    "bdd": "-bdd.dot",
    "ss": "-ss.dot",
}

GALLIUM_PREFIX = "gallium-"
WORKLOAD = re.compile(
    r"^(?P<nf>.+?)-f(?P<flows>\d+)-c(?P<churn>\d+)"
    r"-(?:unif|zipf(?P<skew>\d+(?:_\d+)?))(?:-h(?P<heuristic>.+))?$"
)

NF_NAMES = {
    "fw": "Firewall",
    "nat": "Network Address Translator",
    "pol": "Policer",
    "cl": "Connection Limiter",
    "psd": "Port Scan Detector",
    "hhh": "Hierarchical Heavy Hitters",
    "kvs": "Key-Value Store",
    "hyperloglog": "HyperLogLog",
    "smartcookie": "SmartCookie",
    "meta4": "Meta4",
    "netbeacon": "NetBeacon",
    "horuseye": "HorusEye",
}


@dataclass(frozen=True)
class Solution:
    name: str
    nf: str
    nf_label: str
    nf_name: str
    system: str
    heuristic: Optional[str]
    flows: Optional[int]
    churn_fpm: Optional[int]  # none for a solution that isn't generated for a workload
    skew: Optional[float]
    profile: str
    program: Optional[str]  # solutions with the same program differ only in names and comments
    tput_pps: Optional[int]
    tput_bps: Optional[int]
    recirculations: Optional[int]
    stages: Optional[float]
    sram: Optional[float]
    vliw: Optional[float]
    all_resources: Optional[float]
    bdd_nodes: Optional[int]
    search_steps: int
    search_seconds: float
    backtracks: int
    tput_speculation_mispredictions: int
    speculations: int
    components_speculated: int
    recursive_speculations: int
    plans_built: int
    speculation_us: float
    commit_us: float
    data_structures: list[str]
    utilization: Optional[dict[str, float]]  # every resource's share of the switch's
    files: dict[str, int]  # the size of each of its files, by kind


def renumber_ids(text: str) -> str:
    """Synapse ends names with the internal IDs of its search (`read_1310`, `hash_1_2224_poly`), which change from run
    to run: numbering them in order of first appearance leaves what the program does."""
    ids: dict[str, str] = {}
    return re.sub(
        r"(?<=_)(\d+)(?=_|\b)", lambda match: ids.setdefault(match[1], f"ID{len(ids)}"), text
    )


def get_program_id(p4_file: Path, name: str) -> str:
    program = renumber_ids(re.sub(r"//.*", "", p4_file.read_text().replace(name, "")))
    return hashlib.sha1(program.encode()).hexdigest()[:12]


def get_resources(path: Path) -> dict[str, Optional[float]]:
    resources = parse_tofino_resources_file(path) if path.exists() else None
    return {
        name: getattr(resources, name) if resources else None
        for name in ("stages", "sram", "vliw", "all_resources")
    }


def parse_solution(directory: Path, name: str) -> Solution:
    paths = {kind: directory / f"{name}{suffix}" for kind, suffix in FILES.items()}
    files = {kind: path.stat().st_size for kind, path in paths.items() if path.exists()}

    report = json.loads(paths["json"].read_text())
    is_gallium = name.startswith(GALLIUM_PREFIX)
    workload = WORKLOAD.match(name.removeprefix(GALLIUM_PREFIX))
    nf = workload["nf"] if workload else name.removeprefix(GALLIUM_PREFIX)
    recirculations = (
        re.search(r"^\s*Recirculations:\s*(\d+)", paths["report"].read_text(), re.M)
        if "report" in files
        else None
    )

    return Solution(
        name=name,
        nf=nf,
        nf_label=NF_LABELS.get(nf, nf),
        nf_name=NF_NAMES.get(nf, nf),
        system="Gallium" if is_gallium else "Tessera",
        heuristic=workload["heuristic"] if workload else None,
        flows=int(workload["flows"]) if workload else None,
        churn_fpm=int(workload["churn"]) if workload else None,
        skew=float((workload["skew"] or "0").replace("_", ".")) if workload else None,
        profile=report["profile_file"],
        program=get_program_id(paths["p4"], name) if "p4" in files else None,
        tput_pps=report["tput_estimation_pps"],
        tput_bps=report["tput_estimation_bps"],
        recirculations=int(recirculations[1]) if recirculations else None,
        **get_resources(paths["resources"]),
        bdd_nodes=report["search_meta"]["avg_bdd_size"],
        search_steps=report["search_meta"]["steps"],
        search_seconds=report["search_meta"]["elapsed_time_seconds"],
        backtracks=report["search_meta"]["backtracks"],
        tput_speculation_mispredictions=report["search_meta"]["tput_speculation_mispredictions"],
        speculations=report["global_stats"]["num_phase1_speculations"],
        components_speculated=report["global_stats"]["num_speculated_modules"],
        recursive_speculations=report["global_stats"]["num_phase2_speculations"],
        plans_built=report["global_stats"]["num_execution_plans_generated"],
        speculation_us=report["global_stats"]["time_per_speculation_us"],
        commit_us=report["global_stats"]["time_per_instantiation_us"],
        data_structures=sorted(
            {i["implementation"].split("::")[-1] for i in report["implementations"]}
        ),
        utilization=get_utilization(paths["resources"]) if "resources" in files else None,
        files=files,
    )


def get_utilization(path: Path) -> dict[str, float]:
    return {
        name: round(share, UTILIZATION_DIGITS)
        for name, share in parse_tofino_resource_utilization(path).items()
    }


class SolutionsDirectory:
    """Reads a solution again only when one of its files changed."""

    def __init__(self, directory: Path) -> None:
        self.directory = directory
        self.parsed: dict[str, tuple[tuple[int, ...], Solution]] = {}

    def get_solution(self, name: str) -> Solution:
        paths = [self.directory / f"{name}{suffix}" for suffix in FILES.values()]
        version = tuple(path.stat().st_mtime_ns if path.exists() else 0 for path in paths)
        if name not in self.parsed or self.parsed[name][0] != version:
            self.parsed[name] = (version, parse_solution(self.directory, name))
        return self.parsed[name][1]

    def get_solutions(self) -> tuple[list[Solution], dict[str, str]]:
        """The solutions, in the paper's order of NFs, and why each unreadable one was left out."""
        solutions = []
        errors = {}
        for name in sorted(path.stem for path in self.directory.glob("*.json")):
            try:
                solutions.append(self.get_solution(name))
            except (AssertionError, KeyError, OSError, ValueError, IndexError) as error:
                errors[name] = f"{type(error).__name__}: {error}"

        nf_position = {nf: position for position, nf in enumerate(NF_ORDER)}
        solutions.sort(
            key=lambda s: (
                nf_position.get(s.nf, len(nf_position)),
                s.nf,
                s.system,
                s.heuristic or "",
                s.flows or 0,
                s.churn_fpm or 0,
                s.skew or 0,
            )
        )
        return solutions, errors
