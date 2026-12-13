#!/usr/bin/env python3

# Throughput sweep for the HorusEye expert baseline. Echo methodology, no server: the TG floods the
# DUT ports under test and HorusEye sends every packet back out its ingress port. Same grid as every
# other NF (Zipfian skew x flow churn), repeated for ITERATIONS; the resumable CSV has the format of
# the other sweeps, so the same plotting code reads it.

import argparse
import tomli
import itertools

from pathlib import Path

from rich.console import Console
from rich.progress import Progress

from typing import Optional

from experiments.tput import TGHosts
from experiments.experiment import Experiment, ExperimentTracker, ThroughputReport
from hosts.horuseye import HorusEye, HorusEyeController
from hosts.pktgen import TrafficDist
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

# One of the DUT's four pipes, by default: the generator cannot load all of them enough to tell a
# program that takes two passes per packet from one that takes one (tofino/experiments/resubmit-cost).
ONE_PIPE_DUT_PORTS = list(range(9, 17))

EXPERIMENT_NAME = "HorusEye throughput"
DATA_FILE_NAME = "tput_horuseye.csv"

TOTAL_FLOWS = 40_000
CHURN_FPM = [0, 1_000, 10_000, 100_000, 1_000_000]
ZIPF_PARAMS = [0, 0.2, 0.4, 0.6, 0.8, 1, 1.2]

ITERATIONS = 5

STUCK_PORT_ATTEMPTS = 3

# CHURN_FPM = [1_000_000]
# ZIPF_PARAMS = [1.0]
# ITERATIONS = 1


class HorusEyeThroughput(Experiment):
    def __init__(
        self,
        # Experiment parameters
        name: str,
        save_name: Path,
        # Hosts
        tg_hosts: TGHosts,
        horuseye: HorusEye,
        horuseye_controller: HorusEyeController,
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
        self.horuseye = horuseye
        self.horuseye_controller = horuseye_controller

        # TG controller
        self.broadcast = broadcast
        self.symmetric = symmetric
        self.route = route

        # Pktgen
        self.total_flows = total_flows
        self.zipf_params = zipf_params
        self.churn_values_fpm = churn_values_fpm

        self.console = console

        self.last_stable_rate_mbps: Optional[int] = None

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
                    # A run that goes on from earlier results starts its first search where the last one stopped.
                    self.last_stable_rate_mbps = int(cols[3]) // 1_000_000
        else:
            with open(self.save_name, "w") as f:
                f.write(header)

    def _restart_dut(self) -> None:
        self.horuseye.kill_switchd()
        self.horuseye.launch()
        self.horuseye.wait_ready()
        self.horuseye_controller.setup()

    # HorusEye takes two passes per packet, and a pipe asked for more passes than it carries leaves
    # a port forwarding nothing until bf_switchd restarts (tofino/experiments/resubmit-cost). The
    # search restarts the DUT when that happens under it. A port left stuck by the last step of
    # one search is only seen by the next, which then finds nothing: that is not a measurement,
    # so the DUT is restarted and the point measured again. Each search starts at the rate the
    # last one stopped at instead of the maximum, which asks the pipe for far more than it carries
    # and costs a restart every time.
    def _measure(self, churn_fpm: int) -> Optional[ThroughputReport]:
        for attempt in range(STUCK_PORT_ATTEMPTS):
            report = self.find_stable_throughput(
                tg_controller=self.tg_hosts.tg_controller,
                pktgen=self.tg_hosts.pktgen,
                churn=churn_fpm,
                restart_dut=self._restart_dut,
                start_rate=self.last_stable_rate_mbps,
            )
            if report.dut_egress_pps > 0:
                self.last_stable_rate_mbps = report.requested_bps // 1_000_000
                return report
            self.log(f"The search found no throughput at all ({attempt + 1}/{STUCK_PORT_ATTEMPTS}): restarting the DUT")
            self.tg_hosts.pktgen.stop()
            self._restart_dut()
        return None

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

        self.log("Installing HorusEye")
        self.horuseye.install()

        self.log("Launching HorusEye")
        self.horuseye.launch()

        self.log("Waiting for Tofino TG")
        self.tg_hosts.tg_switch.wait_ready()

        self.log("Waiting for HorusEye")
        self.horuseye.wait_ready()

        self.log("Setting up HorusEye (ports and whitelist)")
        self.horuseye_controller.setup()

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

            report = self._measure(churn_fpm)
            if report is None:
                self.log(f"No measurement for s={s} churn={churn_fpm:,}fpm: left out of the results, a later run will try it again")
                step_progress.update(task_id, description=description, advance=1)
                continue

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
        self.horuseye.kill_switchd()

        step_progress.update(task_id, visible=False)


def main():
    parser = argparse.ArgumentParser()

    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")

    parser.add_argument("--dut-ports", type=int, nargs="+", default=ONE_PIPE_DUT_PORTS, help="DUT client ports to load (default: one pipe)")

    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    log_file = config["logs"]["experiment"]

    exp_tracker = ExperimentTracker()

    tg_hosts = TGHosts(config, use_accelerator=False)

    horuseye = HorusEye(
        hostname=config["hosts"]["switch_dut"],
        repo=config["repo"]["switch_dut"],
        sde=config["devices"]["switch_dut"]["sde"],
        tofino_version=config["devices"]["switch_dut"]["tofino_version"],
        log_file=config["logs"]["switch_dut"],
    )

    horuseye_controller = HorusEyeController(
        hostname=config["hosts"]["switch_dut"],
        repo=config["repo"]["switch_dut"],
        sde=config["devices"]["switch_dut"]["sde"],
        log_file=config["logs"]["controller_dut"],
    )

    # The TG port wired to each DUT port, and the ones for the DUT ports under test.
    tg_port_of_dut_port = dict(zip(config["devices"]["switch_dut"]["client_ports"], config["devices"]["switch_tg"]["dut_ports"]))
    broadcast = [tg_port_of_dut_port[port] for port in args.dut_ports]
    symmetric = []
    route = []

    exp_tracker.add_experiment(
        HorusEyeThroughput(
            name=EXPERIMENT_NAME,
            save_name=DATA_DIR / DATA_FILE_NAME,
            tg_hosts=tg_hosts,
            horuseye=horuseye,
            horuseye_controller=horuseye_controller,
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
    horuseye.kill_switchd()


if __name__ == "__main__":
    main()
