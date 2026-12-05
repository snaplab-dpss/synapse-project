#!/usr/bin/env python3

# Single-point throughput test for the NetBeacon expert baseline. Echo methodology, no server: the
# TG floods every DUT port and NetBeacon sends every packet back out its ingress port. Its
# controller runs as upstream's does, installing the class of every determined flow.

import argparse
import tomli

from pathlib import Path

from typing import Optional

from experiments.tput import TGHosts
from experiments.experiment import Experiment
from hosts.netbeacon import NetBeacon, NetBeaconController
from hosts.pktgen import TrafficDist
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

TOTAL_FLOWS = 40_000
CHURN_FPM = 10_000
ZIPF_PARAM = 1.2

EXPERIMENT_NAME = "NetBeacon throughput"


class NetBeaconThroughput(Experiment):
    def __init__(
        self,
        # Experiment parameters
        name: str,
        # Hosts
        tg_hosts: TGHosts,
        netbeacon: NetBeacon,
        netbeacon_controller: NetBeaconController,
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
        self.netbeacon = netbeacon
        self.netbeacon_controller = netbeacon_controller

        # TG controller
        self.broadcast = broadcast
        self.symmetric = symmetric
        self.route = route

        # Pktgen
        self.total_flows = total_flows
        self.zipf_param = zipf_param
        self.churn_fpm = churn_fpm

    def run(self) -> None:
        self.log("Installing Tofino TG")
        self.tg_hosts.tg_switch.install()

        self.log("Launching Tofino TG")
        self.tg_hosts.tg_switch.launch()

        self.log("Installing NetBeacon")
        self.netbeacon.install()

        self.log("Launching NetBeacon")
        self.netbeacon.launch()

        self.log("Waiting for Tofino TG")
        self.tg_hosts.tg_switch.wait_ready()

        self.log("Waiting for NetBeacon")
        self.netbeacon.wait_ready()

        self.log("Setting up NetBeacon (ports and models)")
        self.netbeacon_controller.setup()

        self.log("Launching the NetBeacon controller")
        self.netbeacon_controller.launch_learning()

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
        )

        print(report)

        self.tg_hosts.pktgen.close()
        self.netbeacon_controller.kill_learning()
        self.netbeacon.kill_switchd()


def main():
    parser = argparse.ArgumentParser()

    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")

    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    log_file = config["logs"]["experiment"]

    tg_hosts = TGHosts(config, use_accelerator=False)

    netbeacon = NetBeacon(
        hostname=config["hosts"]["switch_dut"],
        repo=config["repo"]["switch_dut"],
        sde=config["devices"]["switch_dut"]["sde"],
        tofino_version=config["devices"]["switch_dut"]["tofino_version"],
        log_file=config["logs"]["switch_dut"],
    )

    netbeacon_controller = NetBeaconController(
        hostname=config["hosts"]["switch_dut"],
        repo=config["repo"]["switch_dut"],
        sde=config["devices"]["switch_dut"]["sde"],
        log_file=config["logs"]["controller_dut"],
    )

    experiment = NetBeaconThroughput(
        name=EXPERIMENT_NAME,
        tg_hosts=tg_hosts,
        netbeacon=netbeacon,
        netbeacon_controller=netbeacon_controller,
        broadcast=config["devices"]["switch_tg"]["dut_ports"],
        symmetric=[],
        route=[],
        total_flows=TOTAL_FLOWS,
        zipf_param=ZIPF_PARAM,
        churn_fpm=CHURN_FPM,
        experiment_log_file=log_file,
    )

    experiment.run()

    tg_hosts.terminate()
    netbeacon_controller.kill_learning()
    netbeacon.kill_switchd()


if __name__ == "__main__":
    main()
