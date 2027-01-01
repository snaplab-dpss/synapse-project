#!/usr/bin/env python3

import os
import rich

from dataclasses import dataclass
from enum import Enum
from argparse import ArgumentParser
from pathlib import Path
from itertools import product
from typing import Optional

from helpers.console import exit_with_error
from helpers.orchestrator import Orchestrator, Task

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PROJECT_DIR = (CURRENT_DIR / "..").resolve()

BDD_DIR = PROJECT_DIR / "bdds"
SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"
OUT_DIR = SYNTHESIZED_DIR
PCAP_DIR = PROJECT_DIR / "pcaps"
TOFINO_TOOLS_DIR = PROJECT_DIR / "tofino" / "tools"
TOOLS_DIR = PROJECT_DIR / "tools"
PROFILE_DIR = PROJECT_DIR / "profiles"
SYNAPSE_DIR = PROJECT_DIR / "synapse"
CONFIGS_DIR = PROJECT_DIR / "configs"
PLOTS_DIR = PROJECT_DIR / "plots"

SYNAPSE_BUILD_DIR = SYNAPSE_DIR / "build"
SYNAPSE_BIN_DIR = SYNAPSE_BUILD_DIR / "bin"

DEFAULT_TOTAL_FLOWS = [40_000]
DEFAULT_CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
DEFAULT_ZIPF_PARAMS = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0, 1.2]
DEFAULT_HEURISTICS = ["max-tput"]
# Gallium's predicted throughput, and for some NFs its solution, depends on the profile: it is synthesized for every
# workload, as "gallium-<workload>", and once more from this one profile as "gallium-<nf>", the solution the testbed
# runs.
GALLIUM_HEURISTIC = "gallium"

GALLIUM_PROFILE = (40_000, 1.2, 10_000)  # total flows, zipf parameter, churn (fpm)
HEURISTIC_CHOICES = DEFAULT_HEURISTICS + [GALLIUM_HEURISTIC]

DEFAULT_SEARCH_MEMORY_GIB = 1.0
SEARCH_MEMORY_GIB = {"smartcookie": 5.0}
SEARCH_MEMORY_LIMIT_FACTOR = 4
BUILD_MEMORY_GIB = 32.0
DEFAULT_SEARCH_TIMEOUT_MIN = 30.0


class Target(Enum):
    TOFINO1 = "tofino1"
    TOFINO2 = "tofino2"


DEFAULT_TARGET = Target.TOFINO2


@dataclass
class NF:
    name: str
    bdd: str


NFs = {
    "echo": NF("echo", "echo.bdd"),
    "fwd": NF("fwd", "fwd.bdd"),
    "fw": NF("fw", "fw.bdd"),
    "nat": NF("nat", "nat.bdd"),
    "kvs": NF("kvs", "kvs.bdd"),
    "psd": NF("psd", "psd.bdd"),
    "cl": NF("cl", "cl.bdd"),
    "pol": NF("pol", "pol.bdd"),
    "hhh": NF("hhh", "hhh.bdd"),
    "hyperloglog": NF("hyperloglog", "hyperloglog.bdd"),
    "smartcookie": NF("smartcookie", "smartcookie.bdd"),
    "meta4": NF("meta4", "meta4.bdd"),
    "netbeacon": NF("netbeacon", "netbeacon.bdd"),
    "horuseye": NF("horuseye", "horuseye.bdd"),
}


def assert_bdd(nf: Path):
    if not nf.is_file():
        exit_with_error(f'BDD "{nf}" not found')
    if not nf.name.endswith(".bdd"):
        exit_with_error(f'BDD "{nf}" is not a BDD file')


def get_pcap_base_name(
    nf: NF,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
) -> str:
    pcap = f"{nf.name}-f{total_flows}-c{churn_fpm}-{'unif' if zipf_param == 0.0 else 'zipf'}"
    if zipf_param != 0.0:
        s = str(int(zipf_param) if int(zipf_param) == zipf_param else zipf_param).replace(".", "_")
        pcap += s
    return pcap


def build_synapse(
    debug: bool,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    cmd = "./build-debug.sh" if debug else "./build-release.sh"

    files_consumed = []
    files_produced = [SYNAPSE_BIN_DIR / "synapse"]

    return Task(
        "build_synapse",
        cmd,
        memory_gib=BUILD_MEMORY_GIB,
        cwd=SYNAPSE_DIR,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def run_synapse(
    nf: NF,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
    heuristic: str,
    seed: int,
    target: Target,
    is_testbed_gallium: bool = False,
    walks: Optional[dict[str, Path]] = None,
    skip_synthesis: bool = True,
    search_timeout_sec: Optional[float] = None,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    pcap_base_name = get_pcap_base_name(nf, total_flows, zipf_param, churn_fpm)

    profile_report = f"{pcap_base_name}.json"

    if is_testbed_gallium:
        name = f"{GALLIUM_HEURISTIC}-{nf.name}"
    elif heuristic == GALLIUM_HEURISTIC:
        name = f"{GALLIUM_HEURISTIC}-{pcap_base_name}"
    else:
        name = f"{pcap_base_name}-h{heuristic}"
    synapse_bdd_dot = f"{name}-bdd.dot"
    synapse_ep_dot = f"{name}-ep.dot"
    synapse_ss_dot = f"{name}-ss.dot"
    synapse_report_json = f"{name}.json"
    synapse_cpp = f"{name}.cpp"
    synapse_p4 = f"{name}.p4"

    # NFs with a server on front-panel port 1 (NF device 0) need it wired in the switch config.
    config = {
        "kvs": f"{target.value}-kvs.toml",
        "smartcookie": f"{target.value}-smartcookie.toml",
    }.get(nf.name, f"{target.value}.toml")

    files_consumed = [
        SYNAPSE_BIN_DIR / "synapse",
        BDD_DIR / nf.bdd,
        CONFIGS_DIR / config / PROFILE_DIR / profile_report,
    ]

    files_produced = [
        OUT_DIR / synapse_bdd_dot,
        OUT_DIR / synapse_ep_dot,
        OUT_DIR / synapse_ss_dot,
        OUT_DIR / synapse_report_json,
    ]

    if not skip_synthesis:
        files_produced += [
            OUT_DIR / synapse_cpp,
            OUT_DIR / synapse_p4,
        ]

    profile_visualizer_cmd = f"{SYNAPSE_BIN_DIR / 'synapse'}"
    profile_visualizer_cmd += f" --in {BDD_DIR / nf.bdd}"
    profile_visualizer_cmd += f" --config {CONFIGS_DIR / config}"
    profile_visualizer_cmd += f" --heuristic {heuristic}"
    profile_visualizer_cmd += f" --seed {seed}"
    profile_visualizer_cmd += f" --profile {PROFILE_DIR / profile_report}"
    profile_visualizer_cmd += f" --name {name}"
    profile_visualizer_cmd += f" --out {OUT_DIR}"
    profile_visualizer_cmd += " --skip-synthesis" if skip_synthesis else ""

    if walks:
        if name not in walks:
            raise SystemExit(f"No walk for {name}")
        files_consumed.append(walks[name])
        profile_visualizer_cmd += f" --walk-replay {walks[name]}"

    return Task(
        f"run_synapse_{name}",
        profile_visualizer_cmd,
        memory_gib=SEARCH_MEMORY_GIB.get(nf.name, DEFAULT_SEARCH_MEMORY_GIB),
        memory_limit_gib=SEARCH_MEMORY_LIMIT_FACTOR
        * SEARCH_MEMORY_GIB.get(nf.name, DEFAULT_SEARCH_MEMORY_GIB),
        timeout_sec=search_timeout_sec,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def plot_estimated_tput_synapse_nfs(
    nf: NF,
    total_flows: int,
    heuristic: str,
    zipf_params: list[float],
    churns_fpm: list[int],
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:

    reports = [
        f"{get_pcap_base_name(nf, total_flows, s, c)}-h{heuristic}.json"
        for s, c in product(zipf_params, churns_fpm)
    ]

    files_consumed = [OUT_DIR / report for report in reports]

    # Force replotting every time
    files_produced = []

    cmd = f"./plot_estimated_tput_synapse_nfs.py"
    cmd += f" --nf {nf.name}"
    cmd += f" --total-flows {total_flows}"
    cmd += f" --heuristic {heuristic}"
    cmd += f" --zipf-params {' '.join(map(str, zipf_params))}"
    cmd += f" --churns {' '.join(map(str, churns_fpm))}"

    name = nf.name
    name += f"-f{total_flows}"
    name += f"-h{heuristic}"
    name += f"-s{'_'.join(map(str, zipf_params))}"
    name += f"-c{'_'.join(map(str, churns_fpm))}"

    return Task(
        f"run_plot_estimated_tput_synapse_nfs_{name}",
        cmd,
        cwd=PLOTS_DIR,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def plot_data_structures_synapse_nfs(
    nf: NF,
    total_flows: int,
    heuristic: str,
    zipf_params: list[float],
    churns_fpm: list[int],
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    reports = [
        f"{get_pcap_base_name(nf, total_flows, s, c)}-h{heuristic}.json"
        for s, c in product(zipf_params, churns_fpm)
    ]

    files_consumed = [OUT_DIR / report for report in reports]

    # Force replotting every time
    files_produced = []

    cmd = f"./plot_data_structures_synapse_nfs.py"
    cmd += f" --nf {nf.name}"
    cmd += f" --total-flows {total_flows}"
    cmd += f" --heuristic {heuristic}"
    cmd += f" --zipf-params {' '.join(map(str, zipf_params))}"
    cmd += f" --churns {' '.join(map(str, churns_fpm))}"

    name = nf.name
    name += f"-f{total_flows}"
    name += f"-h{heuristic}"
    name += f"-s{'_'.join(map(str, zipf_params))}"
    name += f"-c{'_'.join(map(str, churns_fpm))}"

    return Task(
        f"run_plot_data_structures_synapse_nfs_{name}",
        cmd,
        cwd=PLOTS_DIR,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


if __name__ == "__main__":
    description = "Synapse batcher script. This will run synapse against a batch of NFs and profiling reports."
    description += f" Profiler dir: {PROFILE_DIR}."
    description += f" Synthesized dir: {SYNTHESIZED_DIR}."

    parser = ArgumentParser(description=description)

    parser.add_argument(
        "--nfs",
        type=str,
        choices=NFs.keys(),
        nargs="+",
        required=True,
        help="Target NFs to profile",
    )
    parser.add_argument(
        "--total-flows",
        type=int,
        nargs="+",
        default=DEFAULT_TOTAL_FLOWS,
        help="Total flows to generate",
    )
    parser.add_argument(
        "--zipf-params", type=float, nargs="+", default=DEFAULT_ZIPF_PARAMS, help="Zipf parameters"
    )
    parser.add_argument(
        "--churns", type=int, nargs="+", default=DEFAULT_CHURN_FPM, help="Churn rate (fpm)"
    )
    parser.add_argument(
        "--heuristics",
        choices=HEURISTIC_CHOICES,
        type=str,
        nargs="+",
        default=DEFAULT_HEURISTICS,
        help="Heuristic to use for searching",
    )
    parser.add_argument("--seed", type=int, default=0, help="Seed for random number generation")
    parser.add_argument(
        "--target",
        choices=[target.value for target in Target],
        default=DEFAULT_TARGET.value,
        help=f"Tofino to synthesize for (default: {DEFAULT_TARGET.value})",
    )
    parser.add_argument(
        "--debug",
        action="store_true",
        default=False,
        help="Enable debug mode (synapse runs much slower)",
    )

    parser.add_argument(
        "--synthesize", action="store_true", default=False, help="Synthesize solutions"
    )
    parser.add_argument(
        "--walks",
        type=Path,
        nargs="+",
        default=[],
        help="Recorded walks to replay, one per solution, named <solution>.walk",
    )
    parser.add_argument("--out-dir", type=Path, default=OUT_DIR, help="Directory for the solutions")
    parser.add_argument(
        "--configs-dir",
        type=Path,
        default=CONFIGS_DIR,
        help="Directory of the targets' configuration files",
    )
    parser.add_argument(
        "--no-plots",
        action="store_true",
        default=False,
        help="Don't plot the solutions' estimates and data structures",
    )

    parser.add_argument(
        "--max-concurrent-tasks",
        type=int,
        default=-1,
        help="Maximum number of concurrent tasks to run. If <= 0, uses number of CPU cores.",
    )
    parser.add_argument(
        "--memory-budget-gib",
        type=float,
        default=None,
        help="Memory the tasks may use together"
        " (default: three quarters of what is available at launch)",
    )
    parser.add_argument(
        "--search-timeout-min",
        type=float,
        default=DEFAULT_SEARCH_TIMEOUT_MIN,
        help=f"A search is killed when it runs longer (default: {DEFAULT_SEARCH_TIMEOUT_MIN:g})",
    )
    parser.add_argument(
        "--show-cmds-output",
        action="store_true",
        default=False,
        help="Show command output during execution",
    )
    parser.add_argument(
        "--show-cmds",
        action="store_true",
        default=False,
        help="Show requested commands during execution",
    )
    parser.add_argument(
        "--show-execution-plan", action="store_true", default=False, help="Show execution plan"
    )
    parser.add_argument("--dry-run", action="store_true", default=False)
    parser.add_argument(
        "--force",
        action="store_true",
        default=False,
        help="Force execution even if files are already produced",
    )

    parser.add_argument(
        "--silence", action="store_true", default=False, help="Silence all output except errors"
    )

    args = parser.parse_args()
    target = Target(args.target)

    if target != DEFAULT_TARGET and args.out_dir.resolve() == SYNTHESIZED_DIR.resolve():
        exit_with_error(
            f"{SYNTHESIZED_DIR} holds the {DEFAULT_TARGET.value} solutions:"
            f" give --out-dir for {target.value}"
        )

    Path.mkdir(PROFILE_DIR, exist_ok=True)
    OUT_DIR = args.out_dir.resolve()
    CONFIGS_DIR = args.configs_dir.resolve()
    Path.mkdir(OUT_DIR, parents=True, exist_ok=True)

    nfs = [NFs[nf_name] for nf_name in args.nfs]
    walks = {walk.name.removesuffix(".walk"): walk.resolve() for walk in args.walks}
    sweep_heuristics = [h for h in args.heuristics if h != GALLIUM_HEURISTIC]
    combinations = [
        (*combination, False)
        for combination in product(args.total_flows, args.zipf_params, args.churns, args.heuristics)
    ]
    if GALLIUM_HEURISTIC in args.heuristics:
        gallium_flows, gallium_zipf, gallium_churn = GALLIUM_PROFILE
        combinations.append((gallium_flows, gallium_zipf, gallium_churn, GALLIUM_HEURISTIC, True))
    total_combinations = len(args.nfs) * len(combinations)

    orchestrator = Orchestrator()

    orchestrator.add_task(
        build_synapse(
            debug=args.debug,
            skip_execution=args.dry_run,
            show_cmds_output=args.show_cmds_output,
            show_cmds=args.show_cmds,
            silence=args.silence,
        )
    )

    for nf in nfs:
        bdd = BDD_DIR / nf.bdd
        assert_bdd(bdd)

        for total_flows, zipf_param, churn, heuristic, is_testbed_gallium in combinations:
            orchestrator.add_task(
                run_synapse(
                    nf,
                    total_flows,
                    zipf_param,
                    churn,
                    heuristic,
                    args.seed,
                    target=target,
                    is_testbed_gallium=is_testbed_gallium,
                    walks=walks,
                    skip_synthesis=not args.synthesize,
                    search_timeout_sec=60 * args.search_timeout_min,
                    skip_execution=args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

        for total_flows, heuristic in product(
            args.total_flows, [] if args.no_plots else sweep_heuristics
        ):
            orchestrator.add_task(
                plot_estimated_tput_synapse_nfs(
                    nf,
                    total_flows,
                    heuristic,
                    args.zipf_params,
                    args.churns,
                    skip_execution=args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

            orchestrator.add_task(
                plot_data_structures_synapse_nfs(
                    nf,
                    total_flows,
                    heuristic,
                    args.zipf_params,
                    args.churns,
                    skip_execution=args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

    rich.print("============ Requested Configuration ============")
    rich.print(f"Target NFs:    {args.nfs}")
    rich.print(f"Total flows:   {args.total_flows}")
    rich.print(f"Zipf params:   {args.zipf_params}")
    rich.print(f"Churn rates:   {args.churns}")
    rich.print(f"Heuristics:    {args.heuristics}")
    rich.print(f"Seed:          {args.seed}")
    rich.print(f"Target:        {target.value}")
    rich.print("-------------------------------------------------")
    rich.print(f"Synthesize:         {'Yes' if args.synthesize else 'No'}")
    rich.print(f"Total combinations: {total_combinations}")
    rich.print(f"Total tasks:        {orchestrator.size()}")
    rich.print("=================================================")

    if args.show_execution_plan:
        orchestrator.visualize()

    orchestrator.run(
        skip_if_already_produced=not args.force,
        max_concurrent_tasks=args.max_concurrent_tasks,
        memory_budget_gib=args.memory_budget_gib,
    )
