#!/usr/bin/env python3
"""What the controller costs per packet, for controllers that do very different work.

Each program sends the controller a fixed, open-loop load through one port and records how many
packets the controller handled and how its time split between the NF's code and committing the
switch transaction. The throughput search cannot show this: it looks for a loss-free rate, and a
saturated controller always loses.

The programs are Gallium's solutions, which leave the stateful logic on the controller:
  - HyperLogLog and NetBeacon keep their state on the controller: transactions with no switch
    operation, behind simple and heavy NF code;
  - HHH and the Policer keep it in switch registers and tables: reads and writes;
  - the NAT and the Firewall install a table entry per new flow: only churn reaches the controller.
"""

import argparse
import tomli

from dataclasses import dataclass
from pathlib import Path
from time import sleep
from typing import Optional, Union

from rich.console import Console
from rich.progress import Progress

from experiments.experiment import Sweep, ExperimentTracker, InvalidWindow, MAX_WINDOW_ATTEMPTS, REST_TIME_SEC
from experiments.tput import ThroughputHosts
from hosts.pktgen import TrafficDist
from hosts.tofino_tg import SnapshotError
from tput_synapse_nfs import NFS, SynapseNF, controller_args
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

PKT_SIZE = 64
# Preamble and inter-frame gap: pktgen paces the wire rate.
L1_OVERHEAD_BYTES = 20
TOTAL_FLOWS = 40_000
SETTLE_TIME_SEC = 2
WINDOW_SEC = 5
DEFAULT_ITERATIONS = 3

# Offered loads, from well under to well over what the path to the controller carries.
DEFAULT_RATES_MBPS = [10, 20, 40, 80, 160, 320]


@dataclass(frozen=True)
class Program:
    nf: str
    churn_fpm: tuple[int, ...]
    # Client ports come in LAN/WAN pairs, LAN first. Most NFs send the controller what arrives
    # from the LAN; HHH and the Policer only act on what arrives from the WAN.
    wan_input: bool = False


PROGRAMS = [
    Program("gallium-hyperloglog", (0,)),
    Program("gallium-netbeacon", (0,)),
    Program("gallium-hhh", (0,), wan_input=True),
    Program("gallium-pol", (0,), wan_input=True),
    Program("gallium-nat", (10_000, 100_000, 1_000_000)),
    Program("gallium-fw", (10_000, 100_000, 1_000_000)),
]


class ControllerLoad(Sweep):
    def __init__(
        self,
        save_name: Path,
        hosts: ThroughputHosts,
        nf: SynapseNF,
        nf_controller_args: list[tuple[str, Union[str, int, float]]],
        churn_values_fpm: tuple[int, ...],
        rates_mbps: list[int],
        dut_ports: list[int],
        tg_input_port: int,
        tg_paired_port: int,
        tg_pktgen_port: int,
        iterations: int,
        experiment_log_file: Optional[str] = None,
        console: Console = Console(),
    ) -> None:
        super().__init__(f"Controller load ({nf.name})", experiment_log_file, iterations)

        self.save_name = save_name
        self.hosts = hosts
        self.nf = nf
        self.nf_controller_args = nf_controller_args
        self.churn_values_fpm = churn_values_fpm
        self.rates_mbps = rates_mbps
        self.dut_ports = dut_ports
        self.tg_input_port = tg_input_port
        self.tg_paired_port = tg_paired_port
        self.tg_pktgen_port = tg_pktgen_port
        self.console = console

        self._sync()

    def _sync(self) -> None:
        header = (
            "#it,program,churn (fpm),requested (pps),window (ns),DUT ingress (pkts),DUT egress (pkts),"
            "controller (pkts),aborted (pkts),NF code (ns),commit (ns)\n"
        )

        self.done: set[tuple[int, int, int]] = set()
        self.save_name.parent.mkdir(parents=True, exist_ok=True)

        if not self.save_name.exists():
            with open(self.save_name, "w") as f:
                f.write(header)
            return

        with open(self.save_name) as f:
            assert f.readline() == header, f"{self.save_name} has a different header"
            for row in f:
                cols = row.split(",")
                if cols[1] == self.nf.name:
                    self.done.add((int(cols[0]), int(cols[2]), int(cols[3])))

    @staticmethod
    def _requested_pps(rate_mbps: int) -> int:
        return round(rate_mbps * 1e6 / ((PKT_SIZE + L1_OVERHEAD_BYTES) * 8))

    def _measure(self) -> tuple[int, int, int, tuple[int, int, int, int]]:
        """(window ns, DUT ingress pkts, DUT egress pkts, controller deltas)."""
        tg_controller = self.hosts.tg_controller
        dut_controller = self.hosts.dut_controller

        for attempt in range(1, MAX_WINDOW_ATTEMPTS + 1):
            try:
                cpu_old = dut_controller.get_cpu_stats()
                mac_old = tg_controller.get_port_stats_from_meta_table()
                sleep(WINDOW_SEC)
                cpu_new = dut_controller.get_cpu_stats()
                mac_new = tg_controller.get_port_stats_from_meta_table()

                # The TG transmits into the DUT's input; the DUT answers there or through the
                # port paired with it, depending on the NF.
                _, ingress = self._mac_pkt_deltas(mac_old, mac_new, [self.tg_input_port])
                egress, _ = self._mac_pkt_deltas(mac_old, mac_new, [self.tg_input_port, self.tg_paired_port])
                cpu = (cpu_new[0] - cpu_old[0], cpu_new[1] - cpu_old[1], cpu_new[2] - cpu_old[2], cpu_new[3] - cpu_old[3])
                # The two snapshots of each kind are WINDOW_SEC apart, give or take the time one
                # takes: the controller's rate uses the MAC window, close enough for a 5 s window.
                return mac_new.timestamp_ns - mac_old.timestamp_ns, ingress, egress, cpu
            except (InvalidWindow, SnapshotError) as e:
                self.log(f"Discarding window {attempt}/{MAX_WINDOW_ATTEMPTS}: {e}")

        raise RuntimeError(f"No valid measurement window in {MAX_WINDOW_ATTEMPTS} attempts")

    def run(self, step_progress: Progress, current_iter: int) -> None:
        points = [(churn, rate) for churn in self.churn_values_fpm for rate in self.rates_mbps]
        todo = [(c, r) for c, r in points if (current_iter, c, self._requested_pps(r)) not in self.done]
        if not todo:
            self.console.log(f"[orange1]Skipping: {self.nf.name} iteration {current_iter}")
            return

        task_id = step_progress.add_task(f"{self.name} (it={current_iter})", total=len(todo))
        hosts = self.hosts

        hosts.tg_switch.install()
        hosts.tg_switch.launch()
        hosts.dut_switch.install(src_in_repo=self.nf.tofino)
        hosts.tg_switch.wait_ready()

        # One input port: the load is what pktgen paces, and only the ports in use need a cable.
        hosts.tg_controller.setup(broadcast=[self.tg_input_port], symmetric=[], route=[], required_ports=[self.tg_pktgen_port, self.tg_input_port, self.tg_paired_port])

        hosts.dut_controller.stop()
        hosts.dut_controller.launch(src_in_repo=self.nf.controller, ports=self.dut_ports, extra_args=self.nf_controller_args)

        hosts.pktgen.close()
        hosts.pktgen.launch(nb_flows=TOTAL_FLOWS, traffic_dist=TrafficDist.UNIFORM, pkt_size=PKT_SIZE, tcp_syn=self.nf.tcp_syn)

        hosts.dut_controller.wait_ready()
        hosts.pktgen.wait_launch()
        hosts.pktgen.set_churn(0)

        self.log("Warming up ports...")
        self.warmup_ports(hosts.tg_controller, hosts.pktgen)
        sleep(REST_TIME_SEC)

        for churn_fpm, rate_mbps in todo:
            step_progress.update(task_id, description=f"{self.name} (it={current_iter} churn={churn_fpm:,}fpm rate={rate_mbps}Mbps)")

            hosts.pktgen.set_churn(churn_fpm)
            hosts.pktgen.set_rate(rate_mbps)
            hosts.pktgen.start()
            sleep(SETTLE_TIME_SEC)

            window_ns, ingress, egress, (pkts, aborted, nf_ns, commit_ns) = self._measure()
            hosts.pktgen.stop()

            per_pkt = f"{nf_ns / pkts / 1e3:.1f} us NF code + {commit_ns / pkts / 1e3:.1f} us commit" if pkts else "no packets"
            self.log(
                f"churn={churn_fpm:,}fpm rate={rate_mbps}Mbps: in {ingress * 1e9 / window_ns:,.0f} pps, out {egress * 1e9 / window_ns:,.0f} pps, "
                f"controller {pkts * 1e9 / window_ns:,.0f} pps ({per_pkt})"
            )

            with open(self.save_name, "a") as f:
                f.write(
                    f"{current_iter},{self.nf.name},{churn_fpm},{self._requested_pps(rate_mbps)},{window_ns},{ingress},{egress},"
                    f"{pkts},{aborted},{nf_ns},{commit_ns}\n"
                )

            step_progress.update(task_id, advance=1)
            sleep(REST_TIME_SEC)

        hosts.pktgen.close()
        hosts.dut_controller.stop()
        step_progress.update(task_id, visible=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")
    parser.add_argument("--programs", type=str, nargs="+", default=[p.nf for p in PROGRAMS], choices=[p.nf for p in PROGRAMS])
    parser.add_argument("--rates-mbps", type=int, nargs="+", default=DEFAULT_RATES_MBPS, help="Offered wire rates")
    parser.add_argument("--iterations", type=int, default=DEFAULT_ITERATIONS)
    parser.add_argument("--out", type=Path, default=DATA_DIR / "tput_controller.csv")
    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    hosts = ThroughputHosts(config, use_accelerator=False)

    dut_ports = list(config["devices"]["switch_dut"]["client_ports"])
    tg_lan_port, tg_wan_port = config["devices"]["switch_tg"]["dut_ports"][:2]
    tg_pktgen_port = config["devices"]["switch_tg"]["pktgen_port"]
    nfs = {nf.name: nf for nf in NFS}

    exp_tracker = ExperimentTracker()
    for program in PROGRAMS:
        if program.nf not in args.programs:
            continue
        nf = nfs[program.nf]
        exp_tracker.add_experiment(
            ControllerLoad(
                save_name=args.out,
                hosts=hosts,
                nf=nf,
                nf_controller_args=controller_args(config, nf),
                churn_values_fpm=program.churn_fpm,
                rates_mbps=args.rates_mbps,
                dut_ports=dut_ports,
                tg_input_port=tg_wan_port if program.wan_input else tg_lan_port,
                tg_paired_port=tg_lan_port if program.wan_input else tg_wan_port,
                tg_pktgen_port=tg_pktgen_port,
                iterations=args.iterations,
                experiment_log_file=config["logs"]["experiment"],
            )
        )
    exp_tracker.run_experiments()

    hosts.terminate()


if __name__ == "__main__":
    main()
