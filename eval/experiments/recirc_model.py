#!/usr/bin/env python3
"""Fixed-load measurements of tofino/testbed/recirc-model, the recirculation performance model's testbed.

Unlike the throughput search, every point offers one fixed load and records what comes out,
loss included: the model predicts the output of a saturated recirculation port, not only where
saturation starts.
"""

from dataclasses import dataclass
from pathlib import Path
from time import sleep
from typing import Optional

from rich.console import Console
from rich.progress import Progress

from experiments.experiment import Experiment, InvalidWindow, MAX_WINDOW_ATTEMPTS, REST_TIME_SEC
from experiments.tput import TGHosts
from hosts.recirc_model import APP_NAME, RecircModelController
from hosts.switch import Switch
from hosts.tofino_tg import SnapshotError

# Preamble (8 B) and inter-frame gap (12 B): what a frame costs on the wire beyond its own bytes.
# Rates are reported at this layer, so a saturated 100G port reads 100G.
L1_OVERHEAD_BYTES = 20

P4_SRC_IN_REPO = Path("tofino") / "testbed" / APP_NAME / f"{APP_NAME}.p4"

NB_FLOWS = 1_000
# Traffic keeps flowing from one point to the next: the settle time lets the recirculation queue
# reach the new point's steady state. The rates are steady enough for a short window.
SETTLE_TIME_SEC = 1
WINDOW_SEC = 2
PORT_CAPACITY_GBPS = 100


@dataclass(frozen=True)
class RecircPoint:
    tin_gbps: float
    s0: float
    s1: float
    # DUT input ports offering tin_gbps between them. The TG copies each packet to every input
    # at the same instant: below line rate, n inputs offer new packets in bursts of n times one
    # port's rate.
    inputs: int

    def __post_init__(self) -> None:
        assert self.inputs >= 1, f"{self.inputs} inputs"
        assert self.tin_gbps <= self.inputs * PORT_CAPACITY_GBPS, f"{self.inputs} input(s) cannot offer {self.tin_gbps}G"


class RecircModelTestbed:
    """The TG, pktgen, and the DUT running recirc-model.p4, brought up once for every experiment.

    The TG copies pktgen's stream to every client port: one 100G port cannot offer the
    recirculation port more than its own capacity. A point with n inputs routes the first n client
    ports; the DUT drops the other copies at ingress, before they reach the recirculation port.
    Ports are duplex, so outputs are inputs' transmit sides.
    """

    def __init__(self, config: dict) -> None:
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
        self.dut_controller = RecircModelController(
            hostname=config["hosts"]["switch_dut"],
            repo=config["repo"]["switch_dut"],
            sde=dut["sde"],
            log_file=config["logs"]["controller_dut"],
        )

        self.inputs: list[int] = list(dut["client_ports"])
        self.tg_port_of_dut_port = dict(zip(self.inputs, config["devices"]["switch_tg"]["dut_ports"]))
        self.up = False

    def bring_up(self) -> None:
        if self.up:
            return

        self.tg.tg_switch.install()
        self.dut_switch.install(P4_SRC_IN_REPO)
        self.tg.tg_switch.launch()
        self.dut_switch.launch(APP_NAME)
        self.tg.tg_switch.wait_ready()
        self.dut_switch.wait_ready()

        tg_ports = [self.tg_port_of_dut_port[p] for p in self.inputs]
        # Only the ports in use (pktgen's and the DUT's): the rest of the TG may not be cabled.
        self.tg.tg_controller.setup(broadcast=tg_ports, symmetric=[], route=[], required_ports=[self.config["devices"]["switch_tg"]["pktgen_port"]] + tg_ports)
        self.dut_controller.setup(routes=[], enable=self.inputs)
        # No wait for the TG ports here: the pktgen-facing one is down until pktgen runs, and the
        # warmup waits for all of them once it does.

        self.up = True

    def routes(self, inputs: int, shared_output: bool) -> list[tuple[int, int]]:
        """The first `inputs` client ports onto the first one's transmit side (the paper's setup:
        one output port), or each back onto its own."""
        assert inputs <= len(self.inputs), f"{inputs} inputs, {len(self.inputs)} client ports"
        used = self.inputs[:inputs]
        return [(i, used[0] if shared_output else i) for i in used]

    def terminate(self) -> None:
        self.tg.tg_switch.kill_switchd()
        self.dut_switch.kill_switchd()


class RecircModelFixedLoad(Experiment):
    def __init__(
        self,
        name: str,
        save_name: Path,
        testbed: RecircModelTestbed,
        points: list[RecircPoint],
        pkt_size: int,
        shared_output: bool,
        iterations: int,
        experiment_log_file: Optional[str] = None,
        console: Console = Console(),
    ) -> None:
        super().__init__(name, experiment_log_file, iterations)

        self.save_name = save_name
        self.testbed = testbed
        self.points = points
        self.pkt_size = pkt_size
        self.shared_output = shared_output
        self.console = console

        self._sync()

    def _sync(self) -> None:
        header = "#it, pkt size (bytes), inputs, T_in requested (bps), s0, s1, window (ns), DUT ingress (pkts), DUT egress (pkts), departures after 1 trip (pkts), after 2 trips (pkts), after 3 trips (pkts)\n"

        self.done: set[tuple[int, RecircPoint]] = set()
        self.save_name.parent.mkdir(parents=True, exist_ok=True)

        if not self.save_name.exists():
            with open(self.save_name, "w") as f:
                f.write(header)
            return

        with open(self.save_name) as f:
            assert f.readline() == header, f"{self.save_name} has a different header"
            for row in f:
                cols = row.split(",")
                if int(cols[1]) != self.pkt_size:
                    continue
                point = RecircPoint(tin_gbps=int(cols[3]) / 1e9, s0=float(cols[4]), s1=float(cols[5]), inputs=int(cols[2]))
                self.done.add((int(cols[0]), point))

    def _pktgen_rate_mbps(self, point: RecircPoint) -> int:
        """pktgen paces a wire rate; each input port gets the whole stream (the TG copies it)."""
        return round(point.tin_gbps / point.inputs * 1e3)

    def _measure(self, point: RecircPoint) -> tuple[int, int, int, dict[int, int]]:
        """(window ns, DUT ingress pkts, DUT egress pkts, departures by trips)."""
        tg_controller = self.testbed.tg.tg_controller
        routes = self.testbed.routes(point.inputs, self.shared_output)
        tg_inputs = [self.testbed.tg_port_of_dut_port[i] for i, _ in routes]
        tg_outputs = sorted({self.testbed.tg_port_of_dut_port[o] for _, o in routes})

        for attempt in range(1, MAX_WINDOW_ATTEMPTS + 1):
            try:
                self.testbed.dut_controller.clear_departures()
                mac_old = tg_controller.get_port_stats_from_meta_table()
                sleep(WINDOW_SEC)
                mac_new = tg_controller.get_port_stats_from_meta_table()
                departures = self.testbed.dut_controller.get_departures()

                # The TG transmits into the DUT's inputs and receives from its outputs (separate
                # counters on a shared port). Copies sent to unrouted inputs are dropped at their
                # ingress: not offered load.
                _, ingress = self._mac_pkt_deltas(mac_old, mac_new, tg_inputs)
                egress, _ = self._mac_pkt_deltas(mac_old, mac_new, tg_outputs)
                return mac_new.timestamp_ns - mac_old.timestamp_ns, ingress, egress, departures
            except (InvalidWindow, SnapshotError) as e:
                self.log(f"Discarding window {attempt}/{MAX_WINDOW_ATTEMPTS}: {e}")

        raise RuntimeError(f"No valid measurement window in {MAX_WINDOW_ATTEMPTS} attempts")

    def run(self, step_progress: Progress, current_iter: int) -> None:
        todo = [p for p in self.points if (current_iter, p) not in self.done]
        if not todo:
            self.console.log(f"[orange1]Skipping: iteration {current_iter}")
            return

        task_id = step_progress.add_task(f"{self.name} (it={current_iter})", total=len(todo))

        self.testbed.bring_up()
        routed_inputs = None

        pktgen = self.testbed.tg.pktgen
        pktgen.launch(nb_flows=NB_FLOWS, pkt_size=self.pkt_size)
        pktgen.wait_launch()
        pktgen.set_churn(0)

        self.log("Warming up ports...")
        self.warmup_ports(self.testbed.tg.tg_controller, pktgen)
        sleep(REST_TIME_SEC)

        for point in todo:
            step_progress.update(task_id, description=f"{self.name} (it={current_iter} {point})")

            if point.inputs != routed_inputs:
                self.testbed.dut_controller.setup(routes=self.testbed.routes(point.inputs, self.shared_output))
                routed_inputs = point.inputs

            self.testbed.dut_controller.set_fractions(point.s0, point.s1)
            pktgen.set_rate(self._pktgen_rate_mbps(point))
            pktgen.start()
            sleep(SETTLE_TIME_SEC)

            window_ns, ingress, egress, departures = self._measure(point)

            wire_bits = (self.pkt_size + L1_OVERHEAD_BYTES) * 8
            self.log(
                f"{point}: "
                f"in {ingress * wire_bits / window_ns:.2f} Gbps, out {egress * wire_bits / window_ns:.2f} Gbps, departures {departures}"
            )

            with open(self.save_name, "a") as f:
                f.write(
                    f"{current_iter},{self.pkt_size},{point.inputs},{round(point.tin_gbps * 1e9)},{point.s0},{point.s1},{window_ns},{ingress},{egress},"
                    f"{departures.get(1, 0)},{departures.get(2, 0)},{departures.get(3, 0)}\n"
                )

            step_progress.update(task_id, advance=1)

        pktgen.stop()
        pktgen.close()
        step_progress.update(task_id, visible=False)
