#!/usr/bin/env python3

# Single-point throughput test for the HorusEye expert baseline. Echo methodology, no server: the
# TG floods the DUT ports under test and HorusEye sends every packet back out its ingress port.

import argparse
import tomli

from pathlib import Path

from typing import Optional

from experiments.tput import TGHosts
from experiments.experiment import Experiment
from hosts.horuseye import HorusEye, HorusEyeController
from hosts.pktgen import TrafficDist
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

TOTAL_FLOWS = 40_000
CHURN_FPM = 10_000
ZIPF_PARAM = 1.2

# One of the DUT's four pipes, by default: the generator cannot load all of them enough to tell a
# program that takes two passes per packet from one that takes one (tofino/experiments/resubmit-cost).
ONE_PIPE_DUT_PORTS = list(range(9, 17))

EXPERIMENT_NAME = "HorusEye throughput"


class HorusEyeThroughput(Experiment):
    def __init__(
        self,
        # Experiment parameters
        name: str,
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
        zipf_param: float,
        churn_fpm: int,
        # Logs
        experiment_log_file: Optional[str] = None,
    ) -> None:
        super().__init__(name, experiment_log_file, 1)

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
        self.zipf_param = zipf_param
        self.churn_fpm = churn_fpm

    # A pipe asked for more passes than it carries leaves a port forwarding nothing until
    # bf_switchd restarts (tofino/experiments/resubmit-cost).
    def _restart_dut(self) -> None:
        self.horuseye.kill_switchd()
        self.horuseye.launch()
        self.horuseye.wait_ready()
        self.horuseye_controller.setup()

    def run(self) -> None:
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

        self.log("Launching pktgen")
        self.tg_hosts.pktgen.launch(
            nb_flows=self.total_flows,
            traffic_dist=TrafficDist.ZIPF,
            zipf_param=self.zipf_param,
            kvs_mode=False,
        )
        self.tg_hosts.pktgen.wait_launch()

        self.log("Starting experiment")

        report = self.find_stable_throughput(
            tg_controller=self.tg_hosts.tg_controller,
            pktgen=self.tg_hosts.pktgen,
            churn=self.churn_fpm,
            restart_dut=self._restart_dut,
        )

        print(report)

        self.tg_hosts.pktgen.close()
        self.horuseye.kill_switchd()


def main():
    parser = argparse.ArgumentParser()

    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")

    parser.add_argument("--dut-ports", type=int, nargs="+", default=ONE_PIPE_DUT_PORTS, help="DUT client ports to load (default: one pipe)")

    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    log_file = config["logs"]["experiment"]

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

    experiment = HorusEyeThroughput(
        name=EXPERIMENT_NAME,
        tg_hosts=tg_hosts,
        horuseye=horuseye,
        horuseye_controller=horuseye_controller,
        broadcast=broadcast,
        symmetric=[],
        route=[],
        total_flows=TOTAL_FLOWS,
        zipf_param=ZIPF_PARAM,
        churn_fpm=CHURN_FPM,
        experiment_log_file=log_file,
    )

    experiment.run()

    tg_hosts.terminate()
    horuseye.kill_switchd()


if __name__ == "__main__":
    main()
