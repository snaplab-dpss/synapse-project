#!/usr/bin/env python3

from hosts.synapse import SynapseController
from hosts.switch import Switch
from hosts.tofino_tg import TofinoTG, TofinoTGController
from hosts.tofino_ta import TofinoTA, TofinoTAController
from hosts.pktgen import Pktgen


class TGHosts:
    tg_switch: TofinoTG
    tg_controller: TofinoTGController
    pktgen: Pktgen

    def __init__(
        self,
        config: dict,
        use_accelerator: bool = False,
    ) -> None:
        if use_accelerator:
            self.tg_switch = TofinoTA(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                tofino_version=config["devices"]["switch_tg"]["tofino_version"],
                log_file=config["logs"]["switch_tg"],
            )

            self.tg_controller = TofinoTAController(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                log_file=config["logs"]["controller_tg"],
            )
        else:
            self.tg_switch = TofinoTG(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                tofino_version=config["devices"]["switch_tg"]["tofino_version"],
                log_file=config["logs"]["switch_tg"],
            )

            self.tg_controller = TofinoTGController(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                log_file=config["logs"]["controller_tg"],
            )

        self.pktgen = Pktgen(
            hostname=config["hosts"]["pktgen"],
            repo=config["repo"]["pktgen"],
            rx_pcie_dev=config["devices"]["pktgen"]["rx_dev"],
            tx_pcie_dev=config["devices"]["pktgen"]["tx_dev"],
            nb_tx_cores=config["devices"]["pktgen"]["nb_tx_cores"],
            log_file=config["logs"]["pktgen"],
        )

    def terminate(self):
        self.tg_switch.kill_switchd()


class ThroughputHosts:
    dut_switch: Switch
    dut_controller: SynapseController
    tg_switch: TofinoTG
    tg_controller: TofinoTGController
    pktgen: Pktgen

    def __init__(
        self,
        config: dict,
        use_accelerator: bool = True,
        debug: bool = False,
    ) -> None:
        self.dut_switch = Switch(
            hostname=config["hosts"]["switch_dut"],
            repo=config["repo"]["switch_dut"],
            sde=config["devices"]["switch_dut"]["sde"],
            tofino_version=config["devices"]["switch_dut"]["tofino_version"],
            log_file=config["logs"]["switch_dut"],
        )

        self.dut_controller = SynapseController(
            hostname=config["hosts"]["switch_dut"],
            repo=config["repo"]["switch_dut"],
            sde=config["devices"]["switch_dut"]["sde"],
            tofino_version=config["devices"]["switch_dut"]["tofino_version"],
            log_file=config["logs"]["controller_dut"],
            debug=debug,
        )

        if use_accelerator:
            self.tg_switch = TofinoTA(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                tofino_version=config["devices"]["switch_tg"]["tofino_version"],
                log_file=config["logs"]["switch_tg"],
            )

            self.tg_controller = TofinoTAController(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                log_file=config["logs"]["controller_tg"],
            )
        else:
            self.tg_switch = TofinoTG(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                tofino_version=config["devices"]["switch_tg"]["tofino_version"],
                log_file=config["logs"]["switch_tg"],
            )

            self.tg_controller = TofinoTGController(
                hostname=config["hosts"]["switch_tg"],
                repo=config["repo"]["switch_tg"],
                sde=config["devices"]["switch_tg"]["sde"],
                log_file=config["logs"]["controller_tg"],
            )

        self.pktgen = Pktgen(
            hostname=config["hosts"]["pktgen"],
            repo=config["repo"]["pktgen"],
            rx_pcie_dev=config["devices"]["pktgen"]["rx_dev"],
            tx_pcie_dev=config["devices"]["pktgen"]["tx_dev"],
            nb_tx_cores=config["devices"]["pktgen"]["nb_tx_cores"],
            log_file=config["logs"]["pktgen"],
        )

    def terminate(self):
        self.dut_switch.kill_switchd()
        self.tg_switch.kill_switchd()
