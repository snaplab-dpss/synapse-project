#!/usr/bin/env python3

# Throughput sweep for the HyperLogLog expert baseline.
#
# HyperLogLog is a monitoring primitive (approximate distinct counting), not a
# KVS, so - unlike tput_netcache / tput_switcharoo - this
# sweep uses NO server. It still drives the same workload knobs as every other
# throughput experiment: Zipfian flow skew and flow churn. These map directly
# onto HyperLogLog's job: churn is the rate at which brand-new distinct flows
# appear (exactly what the estimator counts) and the Zipf parameter controls how
# skewed the flow population is. We measure sustained lossless throughput under
# the "echo" methodology (the TG floods every DUT port, the DUT reflects),
# repeated for ITERATIONS to get error bars.
#
# Results are appended to a resumable CSV whose format matches
# tput_switcharoo.csv / the data-structure sweeps, so the same plotting code can
# consume it. This run takes a long time (len(ZIPF_PARAMS) * len(CHURN_FPM) *
# ITERATIONS stable-throughput searches); it is meant to be left overnight.

import argparse
import tomli
import itertools

from pathlib import Path

from rich.console import Console
from rich.progress import Progress

from typing import Optional

from experiments.tput import TGHosts
from experiments.experiment import Sweep, ExperimentTracker
from hosts.hyperloglog import HyperLogLog, HyperLogLogController
from hosts.pktgen import TrafficDist
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

EXPERIMENT_NAME = "HyperLogLog throughput"
DATA_FILE_NAME = "tput_hyperloglog.csv"

TOTAL_FLOWS = 40_000
CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
ZIPF_PARAMS = [0, 0.2, 0.4, 0.6, 0.8, 1, 1.2]

ITERATIONS = 5

COUNTING_INTERVAL_SEC = 1

# CHURN_FPM = [1_000_000]
# ZIPF_PARAMS = [1.0]
# ITERATIONS = 1


class HyperLogLogThroughput(Sweep):
    def __init__(
        self,
        # Experiment parameters
        name: str,
        save_name: Path,
        # Hosts
        tg_hosts: TGHosts,
        hyperloglog: HyperLogLog,
        hyperloglog_controller: HyperLogLogController,
        # TG controller
        broadcast: list[int],
        symmetric: list[int],
        route: list[tuple[int, int]],
        # Pktgen
        total_flows: int,
        zipf_params: list[float],
        churn_values_fpm: list[int],
        # Logs
        experiment_log_file: Optional[str] = None,
        console: Console = Console(),
    ) -> None:
        super().__init__(name, experiment_log_file, ITERATIONS)

        # Experiment parameters
        self.save_name = save_name

        # Hosts
        self.tg_hosts = tg_hosts
        self.hyperloglog = hyperloglog
        self.hyperloglog_controller = hyperloglog_controller

        # TG controller
        self.broadcast = broadcast
        self.symmetric = symmetric
        self.route = route

        # Pktgen
        self.total_flows = total_flows
        self.zipf_params = zipf_params
        self.churn_values_fpm = churn_values_fpm

        self.console = console

        self._sync()

    def _sync(self):
        header = "#it,s,churn (fpm)"
        header += ",requested (bps),pktgen tput (bps),pktgen tput (pps),DUT ingress (bps),DUT ingress (pps),DUT egress (bps),DUT egress (pps)\n"

        self.experiment_tracker = set()
        self.save_name.parent.mkdir(parents=True, exist_ok=True)

        # If file exists, continue where we left off.
        if self.save_name.exists():
            with open(self.save_name) as f:
                read_header = f.readline()
                assert header == read_header
                for row in f.readlines():
                    cols = row.split(",")
                    i = int(cols[0])
                    s = float(cols[1])
                    churn_fpm = int(cols[2])
                    self.experiment_tracker.add((i, s, churn_fpm))
        else:
            with open(self.save_name, "w") as f:
                f.write(header)

    def run(
        self,
        step_progress: Progress,
        current_iter: int,
    ) -> None:
        combinations = list(itertools.product(self.zipf_params, self.churn_values_fpm))
        task_id = step_progress.add_task(f"{self.name} (it={current_iter})", total=len(combinations))

        # Check if we already have everything before running all the programs.
        completed = True
        for s, churn_fpm in combinations:
            exp_key = (
                current_iter,
                s,
                churn_fpm,
            )
            if exp_key not in self.experiment_tracker:
                completed = False
                break
        if completed:
            return

        self.log("Installing Tofino TG")
        self.tg_hosts.tg_switch.install()

        self.log("Launching Tofino TG")
        self.tg_hosts.tg_switch.launch()

        self.log("Installing HyperLogLog")
        self.hyperloglog.install()

        self.log("Launching HyperLogLog")
        self.hyperloglog.launch()

        self.log("Waiting for Tofino TG")
        self.tg_hosts.tg_switch.wait_ready()

        self.log("Waiting for HyperLogLog")
        self.hyperloglog.wait_ready()

        self.log("Setting up HyperLogLog (bringing up ports)")
        self.hyperloglog_controller.setup()

        self.log("Counting in intervals")
        self.hyperloglog_controller.launch_clearing(COUNTING_INTERVAL_SEC)

        self.log("Configuring Tofino TG")
        self.tg_hosts.tg_controller.setup(
            broadcast=self.broadcast,
            symmetric=self.symmetric,
            route=self.route,
        )

        self.log("Starting experiment")
        launched_s = None

        for s, churn_fpm in combinations:
            exp_key = (
                current_iter,
                s,
                churn_fpm,
            )

            description = f"{self.name} (it={current_iter} s={s} churn={churn_fpm:,}fpm)"

            if exp_key in self.experiment_tracker:
                self.console.log(f"[orange1]Skipping: iteration={current_iter} s={s} churn={churn_fpm:,}fpm")
                step_progress.update(task_id, description=description, advance=1)
                continue

            step_progress.update(task_id, description=description)

            # pktgen is launched once per skew: churn is a runtime command, the flow sequence is not.
            if s != launched_s:
                self.log("Launching pktgen")
                self.tg_hosts.pktgen.close()
                self.tg_hosts.pktgen.launch(
                    nb_flows=self.total_flows,
                    traffic_dist=TrafficDist.ZIPF,
                    zipf_param=s,
                    kvs_mode=False,
                )
                self.tg_hosts.pktgen.wait_launch()
                launched_s = s

            report = self.find_stable_throughput(
                tg_controller=self.tg_hosts.tg_controller,
                pktgen=self.tg_hosts.pktgen,
                churn=churn_fpm,
            )

            with open(self.save_name, "a") as f:
                f.write(f"{current_iter}")
                f.write(f",{s}")
                f.write(f",{churn_fpm}")
                f.write(f",{report.requested_bps}")
                f.write(f",{report.pktgen_bps}")
                f.write(f",{report.pktgen_pps}")
                f.write(f",{report.dut_ingress_bps}")
                f.write(f",{report.dut_ingress_pps}")
                f.write(f",{report.dut_egress_bps}")
                f.write(f",{report.dut_egress_pps}")
                f.write(f"\n")

            step_progress.update(task_id, description=description, advance=1)

        self.tg_hosts.pktgen.close()
        self.hyperloglog_controller.stop_clearing()
        self.hyperloglog.kill_switchd()

        step_progress.update(task_id, visible=False)


def main():
    parser = argparse.ArgumentParser()

    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")

    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    log_file = config["logs"]["experiment"]

    exp_tracker = ExperimentTracker()

    tg_hosts = TGHosts(config, use_accelerator=False)

    hyperloglog = HyperLogLog(
        hostname=config["hosts"]["switch_dut"],
        repo=config["repo"]["switch_dut"],
        sde=config["devices"]["switch_dut"]["sde"],
        tofino_version=config["devices"]["switch_dut"]["tofino_version"],
        log_file=config["logs"]["switch_dut"],
    )

    hyperloglog_controller = HyperLogLogController(
        hostname=config["hosts"]["switch_dut"],
        repo=config["repo"]["switch_dut"],
        sde=config["devices"]["switch_dut"]["sde"],
        log_file=config["logs"]["controller_dut"],
    )

    # Echo methodology: the TG floods every DUT port, the DUT reflects. No paired
    # routing and no server-facing port are involved.
    broadcast = config["devices"]["switch_tg"]["dut_ports"]
    symmetric = []
    route = []

    exp_tracker.add_experiment(
        HyperLogLogThroughput(
            name=EXPERIMENT_NAME,
            save_name=DATA_DIR / DATA_FILE_NAME,
            tg_hosts=tg_hosts,
            hyperloglog=hyperloglog,
            hyperloglog_controller=hyperloglog_controller,
            broadcast=broadcast,
            symmetric=symmetric,
            route=route,
            total_flows=TOTAL_FLOWS,
            zipf_params=ZIPF_PARAMS,
            churn_values_fpm=CHURN_FPM,
            experiment_log_file=log_file,
        )
    )

    exp_tracker.run_experiments()

    tg_hosts.terminate()
    hyperloglog.kill_switchd()


if __name__ == "__main__":
    main()
