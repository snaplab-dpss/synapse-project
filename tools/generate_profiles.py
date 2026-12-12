#!/usr/bin/env python3

import os
import rich

from dataclasses import dataclass, field
from argparse import ArgumentParser
from pathlib import Path
from typing import Callable, Optional, Tuple
from itertools import product

from helpers.orchestrator import Orchestrator, Task

CURRENT_DIR = Path(os.path.abspath(os.path.dirname(__file__)))
PROJECT_DIR = (CURRENT_DIR / "..").resolve()

BDD_DIR = PROJECT_DIR / "bdds"
SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"
PCAP_DIR = PROJECT_DIR / "pcaps"
TOOLS_DIR = PROJECT_DIR / "tools"
PROFILE_DIR = PROJECT_DIR / "profiles"
SYNAPSE_DIR = PROJECT_DIR / "synapse"
CONFIGS_DIR = PROJECT_DIR / "configs"

SYNAPSE_BUILD_DIR = SYNAPSE_DIR / "build"
SYNAPSE_BIN_DIR = SYNAPSE_BUILD_DIR / "bin"

DEVICES = list(range(2, 32))

DEFAULT_NFS = ["echo", "fwd", "fw", "nat", "kvs", "cl", "psd", "pol", "hyperloglog", "smartcookie", "meta4", "hhh"]
DEFAULT_RATE = [10_000_000_000]  # 10 Gbps
DEFAULT_TOTAL_PACKETS = [40_000_000]
DEFAULT_PACKET_SIZE = [64]
DEFAULT_TOTAL_FLOWS = [40_000]
DEFAULT_CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
DEFAULT_ZIPF_PARAMS = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0, 1.2]


@dataclass
class NF:
    name: str
    bdd: str
    pcap_generator: str
    warmup_devices: list[int]
    unique_devices: list[int]
    fwd_rules: list[Tuple[int, int]]
    # Devices the profiler replays on, and which unique device's pcap each of them replays
    # (default: round-robin over unique_devices).
    devices: list[int] = field(default_factory=lambda: list(DEVICES))
    pcap_device: Optional[Callable[[int], int]] = None
    # Extra arguments for this NF's pcap generator.
    pcap_extra_args: str = ""
    # Where the profiler runs, for an NF that names its input files relative to its directory.
    run_dir: Optional[Path] = None

    def get_pcap_generator(self) -> Path:
        return SYNAPSE_BIN_DIR / self.pcap_generator


def odd_warmup_devices():
    return [c for c in DEVICES if c % 2 == 1]


def even_warmup_devices():
    return [c for c in DEVICES if c % 2 == 0]


def connect_every_other_dev():
    return [(i, i + 1) for i in DEVICES if i % 2 == 0]


NFs = {
    "echo": NF(
        "echo",
        "echo.bdd",
        "pcap-generator-echo",
        warmup_devices=[],
        unique_devices=DEVICES[:2],
        fwd_rules=[],
    ),
    "fwd": NF(
        "fwd",
        "fwd.bdd",
        "pcap-generator-fwd",
        warmup_devices=even_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "fw": NF(
        "fw",
        "fw.bdd",
        "pcap-generator-fw",
        warmup_devices=even_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "nat": NF(
        "nat",
        "nat.bdd",
        "pcap-generator-nat",
        warmup_devices=even_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "kvs": NF(
        "kvs",
        "kvs.bdd",
        "pcap-generator-kvs",
        warmup_devices=DEVICES,
        unique_devices=DEVICES[:1],
        fwd_rules=[],
    ),
    "psd": NF(
        "psd",
        "psd.bdd",
        "pcap-generator-psd",
        warmup_devices=odd_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "cl": NF(
        "cl",
        "cl.bdd",
        "pcap-generator-cl",
        warmup_devices=odd_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "pol": NF(
        "pol",
        "pol.bdd",
        "pcap-generator-pol",
        warmup_devices=odd_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "hhh": NF(
        "hhh",
        "hhh.bdd",
        "pcap-generator-hhh",
        warmup_devices=odd_warmup_devices(),
        unique_devices=DEVICES[:2],
        fwd_rules=connect_every_other_dev(),
    ),
    "hyperloglog": NF(
        "hyperloglog",
        "hyperloglog.bdd",
        "pcap-generator-hyperloglog",
        warmup_devices=[],
        unique_devices=DEVICES[:2],
        fwd_rules=[],
    ),
    # The server is on device 0 (the NF's default) and replays its own pcap; every other device is a client.
    "smartcookie": NF(
        "smartcookie",
        "smartcookie.bdd",
        "pcap-generator-smartcookie",
        warmup_devices=[],
        unique_devices=[0, DEVICES[0]],
        fwd_rules=[],
        devices=[0] + DEVICES,
        pcap_device=lambda dev: 0 if dev == 0 else DEVICES[0],
        pcap_extra_args=f"--client-devs {' '.join(map(str, DEVICES))}",
    ),
    # Every device sees the same mix of DNS responses and data, and the warmup (one DNS response per
    # client-server pair) installs the sessions the data is attributed to. The watch list is the
    # file the NF itself is built with, so every name in the pcaps is one the NF knows.
    "meta4": NF(
        "meta4",
        "meta4.bdd",
        "pcap-generator-meta4",
        warmup_devices=DEVICES,
        unique_devices=DEVICES[:2],
        fwd_rules=[],
        pcap_extra_args=f"--domains {PROJECT_DIR / 'dpdk-nfs' / 'meta4' / 'domains.txt'}",
    ),
    "netbeacon": NF(
        "netbeacon",
        "netbeacon.bdd",
        "pcap-generator-netbeacon",
        warmup_devices=[],
        unique_devices=DEVICES[:2],
        fwd_rules=[],
        run_dir=PROJECT_DIR / "dpdk-nfs" / "netbeacon",
    ),
    "horuseye": NF(
        "horuseye",
        "horuseye.bdd",
        "pcap-generator-horuseye",
        warmup_devices=[],
        unique_devices=DEVICES[:2],
        fwd_rules=[],
    ),
}


def panic(msg: str):
    rich.print(f"ERROR: {msg}")
    exit(1)


def assert_bdd(nf: Path):
    if not nf.is_file():
        panic(f'BDD "{nf}" not found')
    if not nf.name.endswith(".bdd"):
        panic(f'BDD "{nf}" is not a BDD file')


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
    nfs: list[NF],
    debug: bool,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    cmd = "./build-debug.sh" if debug else "./build-release.sh"

    files_consumed = []
    files_produced = [nf.get_pcap_generator() for nf in nfs] + [
        SYNAPSE_BIN_DIR / "bdd-synthesizer",
        SYNAPSE_BIN_DIR / "bdd-visualizer",
    ]

    return Task(
        "build_synapse",
        cmd,
        cwd=SYNAPSE_DIR,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def generate_pcaps(
    nf: NF,
    total_packets: int,
    rate: int,
    packet_size: int,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    files_consumed = [nf.get_pcap_generator()]
    files_produced = []

    pcap_base_name = get_pcap_base_name(nf, total_flows, zipf_param, churn_fpm)
    for warmup_dev in set(nf.warmup_devices) & set(nf.unique_devices):
        warmup_pcap = f"{pcap_base_name}-dev{warmup_dev}-warmup.pcap"
        files_produced.append(PCAP_DIR / warmup_pcap)
    for dev in nf.unique_devices:
        pcap = f"{pcap_base_name}-dev{dev}.pcap"
        files_produced.append(PCAP_DIR / pcap)

    if nf.fwd_rules:
        dev_list = " ".join([f"{src},{dst}" for src, dst in nf.fwd_rules if src in nf.unique_devices and dst in nf.unique_devices])
    else:
        dev_list = " ".join([f"{dev}" for dev in nf.unique_devices])

    cmd = f"{nf.get_pcap_generator()}"
    cmd += f" --out {PCAP_DIR}"
    cmd += f" --packets {total_packets}"
    cmd += f" --flows {total_flows}"
    cmd += f" --rate {rate}"
    if nf != NFs["kvs"]:
        cmd += f" --packet-size {packet_size}"
    cmd += f" --churn {churn_fpm}"
    if zipf_param == 0.0:
        cmd += " --traffic uniform"
    else:
        cmd += f" --traffic zipf --zipf-param {zipf_param}"
    cmd += f" --devs {dev_list}"
    cmd += " --seed 0"
    if nf.pcap_extra_args:
        cmd += f" {nf.pcap_extra_args}"

    return Task(
        f"generate_pcap_{nf.name}_f{total_flows}_c{churn_fpm}_zipf{zipf_param}",
        cmd,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def delete_pcaps(
    nf: NF,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    pcap_base_name = get_pcap_base_name(nf, total_flows, zipf_param, churn_fpm)

    data_pcaps = [PCAP_DIR / f"{pcap_base_name}-dev{dev}.pcap" for dev in nf.unique_devices]

    # The pcap generators emit a warmup pcap for a subset of the devices they are
    # given, and *which* devices get one differs per NF (echo/kvs/hyperloglog emit
    # one for every device via `warmup_devices = devices`, the others only for the
    # LAN/WAN device). Rather than try to predict that subset here (getting it wrong
    # leaks warmups, e.g. hyperloglog whose warmup_devices is [] but whose generator
    # still writes them), attempt to delete a warmup for every unique device and let
    # `rm -f` ignore the ones that were never produced.
    warmup_pcaps = [PCAP_DIR / f"{pcap_base_name}-dev{dev}-warmup.pcap" for dev in nf.unique_devices]

    pcaps_to_delete = warmup_pcaps + data_pcaps

    # Only depend on the always-produced files (the data pcaps and the profile report
    # generated by the task that consumes the pcaps) so the deletion is ordered after
    # generation/profiling -- but never skipped just because a never-produced warmup
    # is absent (a missing consumed file skips the whole task).
    files_consumed = list(data_pcaps)
    files_consumed.append(PROFILE_DIR / f"{pcap_base_name}.json")
    files_produced = []

    cmd = f"rm -f {' '.join([str(pcap) for pcap in pcaps_to_delete])}"

    return Task(
        f"delete_pcap_{nf.name}_f{total_flows}_c{churn_fpm}_zipf{zipf_param}",
        cmd,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def generate_profiler(
    nf: NF,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    profiler_name = f"{nf.name}-profiler.cpp"

    files_consumed = [BDD_DIR / nf.bdd, SYNAPSE_BIN_DIR / "bdd-synthesizer"]
    files_produced = [SYNTHESIZED_DIR / profiler_name]

    synthesize_profiler_cmd = f"{SYNAPSE_BIN_DIR / 'bdd-synthesizer'}"
    synthesize_profiler_cmd += f" --target profiler"
    synthesize_profiler_cmd += f" --in {BDD_DIR / nf.bdd}"
    synthesize_profiler_cmd += f" --out {SYNTHESIZED_DIR / profiler_name}"

    return Task(
        f"generate_profiler_{nf.name}",
        synthesize_profiler_cmd,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def compile_profiler(
    nf: NF,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
):
    profiler_name = f"{nf.name}-profiler"

    files_consumed = [SYNTHESIZED_DIR / f"{profiler_name}.cpp", TOOLS_DIR / "Makefile.dpdk"]
    files_produced = [SYNTHESIZED_DIR / "build" / profiler_name]

    compile_profiler_cmd = f"make -f {TOOLS_DIR / 'Makefile.dpdk'}"

    return Task(
        f"compile_profiler_{nf.name}",
        compile_profiler_cmd,
        env_vars={"NF": f"{SYNTHESIZED_DIR / profiler_name}.cpp"},
        cwd=SYNTHESIZED_DIR,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def profile_nf_against_pcaps(
    nf: NF,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    profiler_name = f"{nf.name}-profiler"
    pcap_base_name = get_pcap_base_name(nf, total_flows, zipf_param, churn_fpm)

    report = f"{pcap_base_name}.json"

    unique_warmup_pcaps = []
    for warmup_dev in set(nf.warmup_devices) & set(nf.unique_devices):
        unique_warmup_pcap = f"{pcap_base_name}-dev{warmup_dev}-warmup.pcap"
        unique_warmup_pcaps.append(PCAP_DIR / unique_warmup_pcap)

    unique_pcaps = []
    for dev in nf.unique_devices:
        unique_pcap = f"{pcap_base_name}-dev{dev}.pcap"
        unique_pcaps.append(PCAP_DIR / unique_pcap)

    files_consumed = [SYNTHESIZED_DIR / "build" / profiler_name, *unique_warmup_pcaps, *unique_pcaps]
    files_produced = [PROFILE_DIR / report]

    warmup_pcaps = []
    for i, warmup_dev in enumerate(nf.warmup_devices):
        warmup_pcaps.append(unique_warmup_pcaps[i % len(unique_warmup_pcaps)])

    pcaps = []
    for i, dev in enumerate(nf.devices):
        if nf.pcap_device:
            pcaps.append(PCAP_DIR / f"{pcap_base_name}-dev{nf.pcap_device(dev)}.pcap")
        else:
            pcaps.append(unique_pcaps[i % len(unique_pcaps)])

    cmd_parts = [str(SYNTHESIZED_DIR / "build" / profiler_name), str(PROFILE_DIR / report)]
    cmd_parts += [f"--warmup {warmup_dev}:{warmup_pcap}" for warmup_dev, warmup_pcap in zip(nf.warmup_devices, warmup_pcaps)]
    cmd_parts += [f"{dev}:{pcap}" for dev, pcap in zip(nf.devices, pcaps)]
    profile_cmd = " ".join(cmd_parts)

    return Task(
        f"profile_nf_against_pcap_{nf.name}_f{total_flows}_c{churn_fpm}_zipf{zipf_param}",
        profile_cmd,
        cwd=nf.run_dir,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def generate_profile_visualizer(
    nf: NF,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
    skip_execution: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    pcap_base_name = get_pcap_base_name(nf, total_flows, zipf_param, churn_fpm)

    report = f"{pcap_base_name}.json"
    dot = f"{pcap_base_name}.dot"

    files_consumed = [SYNAPSE_BIN_DIR / "bdd-visualizer", BDD_DIR / nf.bdd, PROFILE_DIR / report]
    files_produced = [PROFILE_DIR / dot]

    profile_visualizer_cmd = f"{SYNAPSE_BIN_DIR / 'bdd-visualizer'}"
    profile_visualizer_cmd += f" --in {BDD_DIR / nf.bdd}"
    profile_visualizer_cmd += f" --profile {PROFILE_DIR / report}"
    profile_visualizer_cmd += f" --out {PROFILE_DIR / dot}"

    return Task(
        f"generate_profile_visualizer_{nf.name}_f{total_flows}_c{churn_fpm}_zipf{zipf_param}",
        profile_visualizer_cmd,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


def generate_profile_stats(
    nf: NF,
    total_flows: int,
    zipf_param: float,
    churn_fpm: int,
    skip_execution: bool = False,
    ignore_skip_if_already_produced: bool = False,
    show_cmds_output: bool = False,
    show_cmds: bool = False,
    silence: bool = False,
) -> Task:
    pcap_base_name = get_pcap_base_name(nf, total_flows, zipf_param, churn_fpm)

    report = f"{pcap_base_name}.json"
    stats = f"{pcap_base_name}.txt"

    files_consumed = [TOOLS_DIR / "profile_stats.py", PROFILE_DIR / report]
    files_produced = [PROFILE_DIR / stats]

    profile_stats_cmd = f"{TOOLS_DIR / 'profile_stats.py'}"
    profile_stats_cmd += f" {PROFILE_DIR / report}"
    profile_stats_cmd += f" --out {PROFILE_DIR / stats}"

    return Task(
        f"generate_profile_stats_{nf.name}_f{total_flows}_c{churn_fpm}_zipf{zipf_param}",
        profile_stats_cmd,
        files_consumed=files_consumed,
        files_produced=files_produced,
        skip_execution=skip_execution,
        ignore_skip_if_already_produced=ignore_skip_if_already_produced,
        show_cmds_output=show_cmds_output,
        show_cmds=show_cmds,
        silence=silence,
    )


if __name__ == "__main__":
    description = "Profiler helper script. This will generate the pcaps and profiles for all the possible combinations of the provided parameters."
    description += f" Profiler dir: {PROFILE_DIR}."
    description += f" Pcap dir: {PCAP_DIR}."

    parser = ArgumentParser(description=description)

    parser.add_argument("--nfs", type=str, choices=NFs.keys(), nargs="+", required=True, help="Target NFs to profile")
    parser.add_argument("--total-packets", type=int, nargs="+", default=DEFAULT_TOTAL_PACKETS, help="Total packets to send")
    parser.add_argument("--rate", type=int, nargs="+", default=DEFAULT_RATE, help="Rate (bps) to send packets at")
    parser.add_argument("--packet-size", type=int, nargs="+", default=DEFAULT_PACKET_SIZE, help="Packet size (bytes)")
    parser.add_argument("--total-flows", type=int, nargs="+", default=DEFAULT_TOTAL_FLOWS, help="Total flows to generate")
    parser.add_argument("--zipf-params", type=float, nargs="+", default=DEFAULT_ZIPF_PARAMS, help="Zipf parameters")
    parser.add_argument("--churn", type=int, nargs="+", default=DEFAULT_CHURN_FPM, help="Churn rate (fpm)")
    parser.add_argument("--debug", action="store_true", default=False, help="Enable debug mode (synapse runs much slower)")

    parser.add_argument("--max-concurrent-tasks", type=int, default=-1, help="Maximum number of concurrent tasks to run. If <= 0, uses number of CPU cores.")
    parser.add_argument("--skip-pcap-generation", action="store_true", default=False, help="Skip pcap generation")
    parser.add_argument("--skip-profiler-generation", action="store_true", default=False, help="Skip profiler generation")
    parser.add_argument("--show-cmds-output", action="store_true", default=False, help="Show command output during execution")
    parser.add_argument("--show-cmds", action="store_true", default=False, help="Show requested commands during execution")
    parser.add_argument("--show-execution-plan", action="store_true", default=False, help="Show execution plan")
    parser.add_argument("--dry-run", action="store_true", default=False)

    parser.add_argument("--force", action="store_true", default=False, help="Force execution **of all tasks** even if files are already produced")
    parser.add_argument("--force-profile-stats", action="store_true", default=False, help="Force regeneration of profile stats")

    parser.add_argument("--silence", action="store_true", default=False, help="Silence all output except errors")

    args = parser.parse_args()

    Path.mkdir(PROFILE_DIR, exist_ok=True)
    Path.mkdir(PCAP_DIR, exist_ok=True)

    combinations = list(
        product(
            args.total_packets,
            args.rate,
            args.packet_size,
            args.total_flows,
            args.zipf_params,
            args.churn,
        )
    )

    total_combinations = len(args.nfs) * len(combinations)

    orchestrator = Orchestrator()

    orchestrator.add_task(
        build_synapse(
            nfs=[NFs[nf_name] for nf_name in args.nfs],
            debug=args.debug,
            skip_execution=args.dry_run,
            show_cmds_output=args.show_cmds_output,
            show_cmds=args.show_cmds,
            silence=args.silence,
        )
    )

    for nf_name in args.nfs:
        nf = NFs[nf_name]
        bdd = BDD_DIR / nf.bdd
        assert_bdd(bdd)

        orchestrator.add_task(
            generate_profiler(
                nf,
                skip_execution=args.skip_profiler_generation or args.dry_run,
                show_cmds_output=args.show_cmds_output,
                show_cmds=args.show_cmds,
                silence=args.silence,
            )
        )

        orchestrator.add_task(
            compile_profiler(
                nf,
                skip_execution=args.dry_run,
                show_cmds_output=args.show_cmds_output,
                show_cmds=args.show_cmds,
                silence=args.silence,
            )
        )

        for total_packets, rate, packet_size, total_flows, zipf_param, churn in combinations:
            orchestrator.add_task(
                generate_pcaps(
                    nf,
                    total_packets,
                    rate,
                    packet_size,
                    total_flows,
                    zipf_param,
                    churn,
                    skip_execution=args.skip_pcap_generation or args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

            orchestrator.add_task(
                profile_nf_against_pcaps(
                    nf,
                    total_flows,
                    zipf_param,
                    churn,
                    skip_execution=args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

            orchestrator.add_task(
                delete_pcaps(
                    nf,
                    total_flows,
                    zipf_param,
                    churn,
                    skip_execution=args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

            orchestrator.add_task(
                generate_profile_visualizer(
                    nf,
                    total_flows,
                    zipf_param,
                    churn,
                    skip_execution=args.dry_run,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

            orchestrator.add_task(
                generate_profile_stats(
                    nf,
                    total_flows,
                    zipf_param,
                    churn,
                    skip_execution=args.dry_run,
                    ignore_skip_if_already_produced=args.force_profile_stats,
                    show_cmds_output=args.show_cmds_output,
                    show_cmds=args.show_cmds,
                    silence=args.silence,
                )
            )

    rich.print("============ Requested Configuration ============")
    rich.print(f"Target NFs:    {args.nfs}")
    rich.print(f"Total packets: {args.total_packets}")
    rich.print(f"Packet sizes:  {args.packet_size}")
    rich.print(f"Total flows:   {args.total_flows}")
    rich.print(f"Zipf params:   {args.zipf_params}")
    rich.print(f"Churn rates:   {args.churn}")
    rich.print("-------------------------------------------------")
    rich.print(f"Skip pcap generation:     {args.skip_pcap_generation}")
    rich.print(f"Skip profiler generation: {args.skip_profiler_generation}")
    rich.print(f"Total combinations:       {total_combinations}")
    rich.print(f"Total tasks:              {orchestrator.size()}")
    rich.print("=================================================")

    if args.show_execution_plan:
        orchestrator.visualize()

    orchestrator.run(
        skip_if_already_produced=not args.force,
        max_concurrent_tasks=args.max_concurrent_tasks,
    )
