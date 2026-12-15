#!/usr/bin/env python3
"""What a second trip through the DUT's ingress pipeline costs (tofino/experiments/resubmit-cost).

Every client port is offered the generator's maximum rate and echoes it, first with each packet
leaving on its first pass and then with each packet resubmitted once. A resubmitted packet passes
no port on its way back in, so any loss in the second mode is the pipeline's.
"""

import argparse
import tomli

from pathlib import Path
from time import sleep
from typing import Optional

from rich.progress import Progress

from experiments.experiment import (
    Sweep,
    ExperimentTracker,
    InvalidWindow,
    MAX_WINDOW_ATTEMPTS,
    PORT_SETUP_RATE,
    PORT_SETUP_TIME_SEC,
    REST_TIME_SEC,
)
from experiments.tput import TGHosts
from hosts.remote import RemoteHost
from hosts.switch import Switch
from hosts.tofino_tg import SnapshotError
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

APP_NAME = "resubmit-cost"
APP_DIR_IN_REPO = Path("tofino") / "experiments" / APP_NAME
P4_SRC_IN_REPO = APP_DIR_IN_REPO / f"{APP_NAME}.p4"

# Forward again at the end: a drop that outlasts resubmit mode is not the pipeline's doing.
DEFAULT_MODES = ["forward", "resubmit", "forward"]
ALL_MODES = ["forward", "mirror", "resubmit", "resubmit-mirror", "resubmit-data"]
DEFAULT_PKT_SIZES = [64, 128, 256]
NB_FLOWS = 1_000
MAX_RATE_MBPS = 100_000
SETTLE_TIME_SEC = 2
WINDOW_SEC = 5
CALL_TIMEOUT_SEC = 60
# A port that echoes less than this share of a trickle of traffic is stuck, not lossy: an
# oversubscribed pipe has left ports returning nothing until bf_switchd restarted.
HEALTHY_ECHO_SHARE = 0.9
MAX_DUT_RESTARTS = 3


class ResubmitCostController:
    """Drives resubmit-cost.py on the DUT, against a bf_switchd already running resubmit-cost.p4."""

    def __init__(self, hostname: str, repo: str, sde: str, log_file: Optional[str] = None) -> None:
        self.host = RemoteHost(hostname, log_file=log_file)
        self.repo = Path(repo)
        sde_install = Path(sde) / "install"

        python_path: Optional[str] = None
        for sde_python_packages in self.host.find("site-packages", sde_install):
            if self.host.remote_dir_exists(sde_python_packages / "tofino"):
                python_path = f"{sde_python_packages / 'tofino'}:{sde_python_packages}"
                break
        if python_path is None:
            self.host.crash("Unable to find SDE python packages")

        self.env_vars = f"SDE={sde} SDE_INSTALL={sde_install} PYTHONPATH={python_path}"

    def _run(self, args: str) -> str:
        cmd = self.host.run_command(f"timeout -k 5 {CALL_TIMEOUT_SEC} env {self.env_vars} ./{APP_NAME}.py {args}", dir=self.repo / APP_DIR_IN_REPO)
        output = cmd.watch()
        self.host.log(output)
        status = cmd.recv_exit_status()
        if status != 0:
            self.host.crash(f"{APP_NAME}.py {args} exited with code {status}.")
        return output

    def setup(self, routes: list[tuple[int, int]], enable: list[int]) -> None:
        self._run(f"setup --enable {' '.join(map(str, enable))} " + " ".join(f"--route {i} {o}" for i, o in routes))

    def pipes(self, ports: list[int]) -> dict[int, int]:
        """Front-panel port -> pipe."""
        pipes = {}
        for line in self._run(f"ports {' '.join(map(str, ports))}").splitlines():
            parts = line.strip().split(":")
            if len(parts) == 3 and all(p.isdigit() for p in parts):
                pipes[int(parts[0])] = int(parts[2])
        return pipes

    def set_broadcast(self, ports: list[int], copies: int) -> None:
        self._run(f"broadcast --copies {copies} {' '.join(map(str, ports))}")

    def set_mode(self, mode: str) -> None:
        self._run(f"mode {mode}")

    def set_mirror_port(self, port: int) -> None:
        self._run(f"mirror-to {port}")

    def get_mirrored(self) -> int:
        for line in self._run("mirrored").splitlines():
            if line.strip().startswith("mirrored:"):
                return int(line.strip().split(":")[1])
        raise RuntimeError("No mirrored count in the controller's output")

    def get_passes(self) -> dict[int, int]:
        passes = {}
        for line in self._run("passes").splitlines():
            parts = line.strip().split(":")
            if len(parts) == 2 and all(p.isdigit() for p in parts):
                passes[int(parts[0])] = int(parts[1])
        return passes


class ResubmitCost(Sweep):
    def __init__(self, config: dict, save_name: Path, pkt_sizes: list[int], modes: list[str], dut_ports: Optional[list[int]], iterations: int) -> None:
        super().__init__("Resubmit cost", config["logs"]["experiment"], iterations)

        self.save_name = save_name
        self.pkt_sizes = pkt_sizes
        self.modes = modes
        self.rate_mbps = MAX_RATE_MBPS
        self.config = config
        self.tg = TGHosts(config, use_accelerator=False)

        dut = config["devices"]["switch_dut"]
        self.dut_switch = Switch(
            hostname=config["hosts"]["switch_dut"],
            repo=config["repo"]["switch_dut"],
            sde=dut["sde"],
            tofino_version=dut["tofino_version"],
            log_file=config["logs"]["switch_dut"],
        )
        self.dut_controller = ResubmitCostController(
            hostname=config["hosts"]["switch_dut"],
            repo=config["repo"]["switch_dut"],
            sde=dut["sde"],
            log_file=config["logs"]["controller_dut"],
        )

        tg_port_of_dut_port = dict(zip(dut["client_ports"], config["devices"]["switch_tg"]["dut_ports"]))
        self.dut_ports: list[int] = list(dut_ports) if dut_ports else list(dut["client_ports"])
        for port in self.dut_ports:
            assert port in tg_port_of_dut_port, f"DUT port {port} is not a client port"
        # The TG copies the generator's stream to these ports only: the rest of the DUT gets nothing.
        self.tg_ports: list[int] = [tg_port_of_dut_port[p] for p in self.dut_ports]
        self.up = False

        if not self.save_name.exists():
            self.save_name.parent.mkdir(parents=True, exist_ok=True)
            with open(self.save_name, "w") as f:
                f.write("#it, pkt size (bytes), mode, ports, window (ns), DUT ingress (pkts), DUT egress (pkts), first passes (pkts), second passes (pkts)\n")

    def bring_up(self) -> None:
        if self.up:
            return

        self.tg.tg_switch.install()
        self.dut_switch.install(P4_SRC_IN_REPO)
        self.tg.tg_switch.launch()
        self.dut_switch.launch(APP_NAME)
        self.tg.tg_switch.wait_ready()
        self.dut_switch.wait_ready()

        self.tg.tg_controller.setup(
            broadcast=self.tg_ports,
            symmetric=[],
            route=[],
            required_ports=[self.config["devices"]["switch_tg"]["pktgen_port"]] + self.tg_ports,
        )
        self._configure_dut()
        self.log(f"DUT port -> pipe: {self.dut_controller.pipes(self.dut_ports)}")
        self.up = True

    def _configure_dut(self) -> None:
        self.dut_controller.setup(routes=[(p, p) for p in self.dut_ports], enable=self.dut_ports)
        self.dut_controller.set_mirror_port(self.config["devices"]["switch_dut"]["server_port"])

    def _stuck_ports(self) -> list[int]:
        """TG ports whose trickle of traffic the DUT does not echo back, in forward mode."""
        tg_controller = self.tg.tg_controller
        pktgen = self.tg.pktgen

        self.dut_controller.set_mode("forward")
        tg_controller.set_acceleration(1)
        pktgen.set_rate(PORT_SETUP_RATE)
        tg_controller.wait_for_ports()

        mac_old = tg_controller.get_port_stats_from_meta_table()
        pktgen.start()
        sleep(PORT_SETUP_TIME_SEC)
        pktgen.stop()
        sleep(REST_TIME_SEC)
        mac_new = tg_controller.get_port_stats_from_meta_table()
        tg_controller.reset_to_default_acceleration()

        stuck = []
        for port in self.tg_ports:
            rx, tx = self._mac_pkt_deltas(mac_old, mac_new, [port])
            if tx == 0 or rx < HEALTHY_ECHO_SHARE * tx:
                self.log(f"TG port {port}: sent {tx} packets, {rx} came back")
                stuck.append(port)
        return stuck

    def ensure_dut_echoes(self) -> None:
        """Before any warm-up: restart the DUT's bf_switchd for as long as a port does not echo."""
        stuck: list[int] = []
        for restart in range(MAX_DUT_RESTARTS + 1):
            stuck = self._stuck_ports()
            if not stuck:
                self.log("Every port echoes: no bf_switchd restart needed")
                return
            if restart == MAX_DUT_RESTARTS:
                break
            self.log(f"TG ports {stuck} get nothing back: restarting the DUT's bf_switchd ({restart + 1}/{MAX_DUT_RESTARTS})")
            self.dut_switch.kill_switchd()
            self.dut_switch.launch(APP_NAME)
            self.dut_switch.wait_ready()
            self._configure_dut()
        raise RuntimeError(f"TG ports {stuck} still get nothing back after {MAX_DUT_RESTARTS} bf_switchd restarts")

    def _measure(self) -> tuple[int, int, int]:
        tg_controller = self.tg.tg_controller
        for attempt in range(1, MAX_WINDOW_ATTEMPTS + 1):
            try:
                mac_old = tg_controller.get_port_stats_from_meta_table()
                sleep(WINDOW_SEC)
                mac_new = tg_controller.get_port_stats_from_meta_table()
                # The TG transmits into the DUT and receives its echo on the same ports.
                egress, ingress = self._mac_pkt_deltas(mac_old, mac_new, self.tg_ports)
                # Per port, what came back of what went in: a port that echoes nothing looks like
                # a uniform loss in the totals.
                echoed = {}
                for port in self.tg_ports:
                    rx, tx = self._mac_pkt_deltas(mac_old, mac_new, [port])
                    echoed[port] = round(rx / tx, 4) if tx else None
                self.log(f"Echoed share per TG port: {echoed}")
                return mac_new.timestamp_ns - mac_old.timestamp_ns, ingress, egress
            except (InvalidWindow, SnapshotError) as e:
                self.log(f"Discarding window {attempt}/{MAX_WINDOW_ATTEMPTS}: {e}")
        raise RuntimeError(f"No valid measurement window in {MAX_WINDOW_ATTEMPTS} attempts")

    def run(self, step_progress: Progress, current_iter: int) -> None:
        task_id = step_progress.add_task(f"{self.name} (it={current_iter})", total=len(self.pkt_sizes) * len(self.modes))
        self.bring_up()
        pktgen = self.tg.pktgen

        for pkt_size in self.pkt_sizes:
            pktgen.launch(nb_flows=NB_FLOWS, pkt_size=pkt_size)
            pktgen.wait_launch()
            pktgen.set_churn(0)

            self.ensure_dut_echoes()
            self.log("Warming up ports...")
            self.warmup_ports(self.tg.tg_controller, pktgen)
            sleep(REST_TIME_SEC)

            for mode in self.modes:
                self.dut_controller.set_mode(mode)
                pktgen.set_rate(self.rate_mbps)
                pktgen.start()
                sleep(SETTLE_TIME_SEC)

                window_ns, ingress, egress = self._measure()
                passes = self.dut_controller.get_passes()
                if "mirror" in mode:
                    self.log(f"Mirrored copies that reached egress so far: {self.dut_controller.get_mirrored()}")
                pktgen.stop()
                sleep(REST_TIME_SEC)

                self.log(
                    f"{pkt_size}B {mode}: in {ingress * 1e3 / window_ns:.1f} Mpps, out {egress * 1e3 / window_ns:.1f} Mpps "
                    f"({egress / ingress:.3f}), passes {passes}"
                )
                with open(self.save_name, "a") as f:
                    f.write(f"{current_iter},{pkt_size},{mode},{len(self.dut_ports)},{window_ns},{ingress},{egress},{passes.get(1, 0)},{passes.get(2, 0)}\n")
                step_progress.update(task_id, advance=1)

            pktgen.close()

        step_progress.update(task_id, visible=False)

    def dut_broadcast(self, pkt_size: int, feed_port: int, copies_per_port: list[int]) -> None:
        """How much the DUT itself can emit on every client port at once.

        The TG sends the generator's stream to one DUT port and the DUT copies it to all of its
        client ports. The TG cannot take that much in, but its MACs count every frame that
        arrives, and that count is what the DUT put on the wire.
        """
        assert not self.up
        tg_controller = self.tg.tg_controller
        pktgen = self.tg.pktgen
        tg_port_of_dut_port = dict(zip(self.dut_ports, self.tg_ports))

        self.tg.tg_switch.install()
        self.dut_switch.install(P4_SRC_IN_REPO)
        self.tg.tg_switch.launch()
        self.dut_switch.launch(APP_NAME)
        self.tg.tg_switch.wait_ready()
        self.dut_switch.wait_ready()
        tg_controller.setup(
            broadcast=[tg_port_of_dut_port[feed_port]],
            symmetric=[],
            route=[],
            required_ports=[self.config["devices"]["switch_tg"]["pktgen_port"]] + self.tg_ports,
        )
        self.dut_controller.setup(routes=[(feed_port, feed_port)], enable=self.dut_ports)
        self.dut_controller.set_mode("broadcast")
        pipes = self.dut_controller.pipes(self.dut_ports)
        self.up = True

        pktgen.launch(nb_flows=NB_FLOWS, pkt_size=pkt_size)
        pktgen.wait_launch()
        pktgen.set_churn(0)
        tg_controller.wait_for_ports()
        pktgen.set_rate(self.rate_mbps)

        for copies in copies_per_port:
            self.dut_controller.set_broadcast(self.dut_ports, copies)
            self.dut_controller.set_mode("broadcast")
            pktgen.start()
            sleep(SETTLE_TIME_SEC)
            mac_old = tg_controller.get_port_stats_from_meta_table()
            sleep(WINDOW_SEC)
            mac_new = tg_controller.get_port_stats_from_meta_table()
            pktgen.stop()
            sleep(REST_TIME_SEC)

            window_ns = mac_new.timestamp_ns - mac_old.timestamp_ns
            _, fed = self._mac_pkt_deltas(mac_old, mac_new, [tg_port_of_dut_port[feed_port]])
            emitted, _ = self._mac_pkt_deltas(mac_old, mac_new, self.tg_ports)
            per_pipe: dict[int, int] = {}
            per_port = {}
            for dut_port in self.dut_ports:
                port_emitted, _ = self._mac_pkt_deltas(mac_old, mac_new, [tg_port_of_dut_port[dut_port]])
                per_pipe[pipes[dut_port]] = per_pipe.get(pipes[dut_port], 0) + port_emitted
                per_port[dut_port] = round(port_emitted * 1e3 / window_ns, 1)
            self.log(
                f"DUT broadcast {pkt_size}B, {copies} per port: fed {fed * 1e3 / window_ns:.1f} Mpps, "
                f"emitted {emitted * 1e3 / window_ns:.1f} Mpps on {len(self.dut_ports)} ports "
                f"({emitted / (fed * copies * len(self.dut_ports)):.4f} of the copies)"
            )
            self.log(f"Per DUT pipe (Mpps): { {pipe: round(pkts * 1e3 / window_ns, 1) for pipe, pkts in sorted(per_pipe.items())} }")
            self.log(f"Per DUT port (Mpps): {per_port}")
            with open(self.save_name, "a") as f:
                f.write(f"0,{pkt_size},broadcast-x{copies},{len(self.dut_ports)},{window_ns},{fed},{emitted},0,0\n")

        pktgen.close()

    def _restart_dut(self, mode: str) -> None:
        self.dut_switch.kill_switchd()
        self.dut_switch.launch(APP_NAME)
        self.dut_switch.wait_ready()
        self._configure_dut()
        self.dut_controller.set_mode(mode)

    def search(self, pkt_size: int, mode: str, recover: bool) -> None:
        """The harness's stable-throughput search against this program: it starts at the maximum
        rate, which in a resubmit mode at 64 B overloads a pipe and leaves a port stuck. With
        `recover` the search may restart the DUT; without, it runs as it always has."""
        self.bring_up()
        pktgen = self.tg.pktgen
        pktgen.launch(nb_flows=NB_FLOWS, pkt_size=pkt_size)
        pktgen.wait_launch()
        pktgen.set_churn(0)

        self.ensure_dut_echoes()
        self.dut_controller.set_mode(mode)

        self.log(f"Stable throughput search: {pkt_size}B, mode {mode}, {'with' if recover else 'without'} DUT restarts")
        report = self.find_stable_throughput(
            tg_controller=self.tg.tg_controller,
            pktgen=pktgen,
            churn=0,
            restart_dut=(lambda: self._restart_dut(mode)) if recover else None,
        )
        self.log(f"Search result ({pkt_size}B, mode {mode}, recover={recover}): {report.dut_egress_pps / 1e6:.1f} Mpps out, {report.dut_ingress_pps / 1e6:.1f} Mpps in, loss {report.loss * 100:.3f}%")

        pktgen.stop()
        pktgen.close()

    def terminate(self) -> None:
        self.tg.tg_switch.kill_switchd()
        self.dut_switch.kill_switchd()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")
    parser.add_argument("--pkt-sizes", type=int, nargs="+", default=DEFAULT_PKT_SIZES, help="Frame sizes (bytes, CRC included)")
    parser.add_argument("--iterations", type=int, default=1)
    parser.add_argument("--out", type=Path, default=DATA_DIR / "tput_resubmit_cost.csv")
    parser.add_argument("--modes", nargs="+", choices=ALL_MODES, default=DEFAULT_MODES, help="Modes to measure at each packet size, in order")
    parser.add_argument("--dut-ports", type=int, nargs="+", help="DUT client ports to use (default: all of them)")
    parser.add_argument(
        "--search",
        choices=["recover", "no-recover"],
        nargs="+",
        help="Instead of the fixed-load measurements, run the stable-throughput search in the first of --modes, with and/or without DUT restarts",
    )
    parser.add_argument(
        "--dut-broadcast",
        type=int,
        nargs="+",
        metavar="COPIES",
        help="Instead: the DUT copies one port's traffic to every client port, this many times each, to measure what it can emit",
    )
    parser.add_argument("--feed-port", type=int, help="With --dut-broadcast, the DUT port the TG feeds (default: the first client port)")
    parser.add_argument("--rate-mbps", type=int, default=MAX_RATE_MBPS, help="Wire rate the generator offers each port (default: its maximum)")
    parser.add_argument("--keep-switches", action="store_true", help="Leave bf_switchd running on both switches at the end, to inspect their state")
    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    experiment = ResubmitCost(config, args.out, args.pkt_sizes, args.modes, args.dut_ports, args.iterations)
    experiment.rate_mbps = args.rate_mbps

    if args.dut_broadcast:
        for pkt_size in args.pkt_sizes:
            experiment.dut_broadcast(pkt_size, args.feed_port or experiment.dut_ports[0], args.dut_broadcast)
    elif args.search:
        for pkt_size in args.pkt_sizes:
            for how in args.search:
                experiment.search(pkt_size, args.modes[0], recover=(how == "recover"))
    else:
        exp_tracker = ExperimentTracker()
        exp_tracker.add_experiment(experiment)
        exp_tracker.run_experiments()

    if not args.keep_switches:
        experiment.terminate()


if __name__ == "__main__":
    main()
