from time import monotonic, sleep
from datetime import datetime
from typing import Callable, Optional
from pathlib import Path
from dataclasses import dataclass

from rich.console import Group
from rich.live import Live
from rich.progress import (
    BarColumn,
    Progress,
    TextColumn,
    TimeElapsedColumn,
    TimeRemainingColumn,
)

from hosts.tofino_tg import TofinoTGController, SnapshotError
from hosts.pktgen import Pktgen

MIN_THROUGHPUT = 100  # 100 Mbps
MAX_THROUGHPUT = 100_000  # 100 Gbps
ITERATION_DURATION_SEC = 5
MAX_ACCEPTABLE_LOSS = 0.001  # 0.1%
# A probe that passes while delivering within this much of the load a higher requested rate delivered
# when it failed was the same experiment: the traffic generator saturated, and the rates in between
# can only re-toss the loss criterion's coin. The search stops there.
SATURATION_TOLERANCE = 0.02
# A search given a start rate tries next a rate this far from it, then twice as far, and so on.
START_RATE_FIRST_STEP = 0.0025
PORT_SETUP_PRECISION = 0.1  # 10%
PORT_SETUP_TIME_SEC = 5
PORT_SETUP_RATE = 1  # 1 Mbps
WARMUP_TIME_SEC = 5
WARMUP_RATE = 1_000  # 1 Gbps
REST_TIME_SEC = 2
BOGUS_RETRIES = 1
MAX_WARMUP_RETRIES = 10
MAX_WINDOW_ATTEMPTS = 3
MAX_DUT_RESTARTS = 3
# A DUT that is still warming up loses less with every window; a broken one loses the same share
# every time. A window counts as no better than the one before when its loss is above this fraction
# of it, and this many of those in a row is a plateau.
WARMUP_PLATEAU_RATIO = 0.9
WARMUP_PLATEAU_WINDOWS = 2

DEFAULT_THROUGHPUT_SEARCH_STEPS = 10
DEFAULT_EXPERIMENT_ITERATIONS = 5


class InvalidWindow(Exception):
    """Two counter snapshots whose difference cannot be a measurement."""


@dataclass
class ThroughputReport:
    requested_bps: int
    pktgen_bps: int
    pktgen_pps: int
    dut_ingress_bps: int
    dut_ingress_pps: int
    dut_egress_bps: int
    dut_egress_pps: int
    loss: float

    def __str__(self):
        s = ""
        s += f"Requested:   {self.requested_bps/1e9:12.5f} Gbps\n"
        s += f"Pktgen:      {self.pktgen_bps/1e9:12.5f} Gbps {self.pktgen_pps/1e6:12.5f} Mpps\n"
        s += f"DUT ingress: {self.dut_ingress_bps/1e9:12.5f} Gbps {self.dut_ingress_pps/1e6:12.5f} Mpps\n"
        s += f"DUT egress:  {self.dut_egress_bps/1e9:12.5f} Gbps {self.dut_egress_pps/1e6:12.5f} Mpps\n"
        s += f"Loss:        {self.loss*100:12.5f}%"
        return s


class Experiment:
    def __init__(
        self,
        name: str,
        log_file: Optional[str] = None,
        iterations: int = DEFAULT_EXPERIMENT_ITERATIONS,
    ) -> None:
        self.name = name
        self.iterations = iterations

        if log_file:
            out_file_path = Path(log_file)

            if out_file_path.exists():
                assert out_file_path.is_file()
                self.log_file = open(log_file, "a")
            else:
                out_file_path.parents[0].mkdir(parents=True, exist_ok=True)
                self.log_file = open(log_file, "w")
        else:
            self.log_file = None

        self.log()
        self.log(f"=================== {name} ===================")

    def log(self, msg=""):
        now = datetime.now()
        ts = now.strftime("%Y-%m-%d %H:%M:%S")
        if self.log_file:
            print(f"[{ts}][{self.name}] {msg}", file=self.log_file, flush=True)
        else:
            print(f"[{ts}][{self.name}] {msg}", flush=True)

    def warmup_ports(
        self,
        tg_controller: TofinoTGController,
        pktgen: Pktgen,
    ) -> None:
        tg_controller.set_acceleration(1)
        pktgen.set_rate(PORT_SETUP_RATE)

        tg_controller.wait_for_ports()

        ports_are_ready = False
        while not ports_are_ready:
            ports_are_ready = True

            meta_port_stats_old = tg_controller.get_port_stats_from_meta_table()
            pktgen.start()
            sleep(PORT_SETUP_TIME_SEC)
            pktgen.stop()
            meta_port_stats_new = tg_controller.get_port_stats_from_meta_table()

            self.log()
            self.log(f"Meta stats old {meta_port_stats_old}")
            self.log(f"Meta stats new {meta_port_stats_new}")

            tx_reference = None
            for port in tg_controller.broadcast_ports:
                tx = max(0, meta_port_stats_new[port].FramesTransmittedOK - meta_port_stats_old[port].FramesTransmittedOK)
                self.log(f"Port {port} TX {tx}")

                if tx_reference is None and tx != 0:
                    tx_reference = tx

                if tx_reference is not None:
                    rel_diff = abs(tx - tx_reference) / tx_reference
                    if rel_diff > PORT_SETUP_PRECISION:
                        ports_are_ready = False
                        self.log(f"Port {port} is not ready yet ({rel_diff} > {PORT_SETUP_PRECISION}). Retrying...")
                        sleep(1)
                        break

        self.log("Ports are ready now.")
        self.log()

        tg_controller.reset_to_default_acceleration()

    @staticmethod
    def _mac_pkt_deltas(mac_old, mac_new, ports) -> tuple[int, int]:
        """Sum (rx, tx) frame deltas over `ports` from two MAC ($PORT_STAT) snapshots.

        We use the MAC FramesReceivedOK/FramesTransmittedOK counters (read
        atomically per port) rather than the traffic-generator's P4 in/out
        counters: the P4 counters are two separate tables read in two separate,
        non-atomic entry_get calls whose from_hw read under-counts, so their ratio
        is dominated by measurement noise (it can even go negative). The MAC
        counters give the true, balanced rx/tx.

        MAC counters only grow, so a port missing from a snapshot or one whose
        counter went backwards means the window cannot be trusted: InvalidWindow
        names the ports and their values.
        """
        nb_rx = 0
        nb_tx = 0
        problems = []
        for port in sorted(ports):
            if port not in mac_old or port not in mac_new:
                problems.append(f"port {port} missing from a snapshot")
                continue
            old, new = mac_old[port], mac_new[port]
            rx = new.FramesReceivedOK - old.FramesReceivedOK
            tx = new.FramesTransmittedOK - old.FramesTransmittedOK
            if rx < 0 or tx < 0:
                problems.append(f"port {port} went backwards (rx {old.FramesReceivedOK:,} -> {new.FramesReceivedOK:,}, tx {old.FramesTransmittedOK:,} -> {new.FramesTransmittedOK:,})")
            nb_rx += rx
            nb_tx += tx
        if problems:
            raise InvalidWindow("; ".join(problems))
        return nb_rx, nb_tx

    def _warm_up_dut(self, tg_controller: TofinoTGController, pktgen: Pktgen, give_up_on_plateau: bool) -> bool:
        """Offer the warm-up load until the DUT forwards it within the loss budget. False if it
        never does, or with `give_up_on_plateau` as soon as its loss stops falling; traffic keeps
        flowing either way."""
        pktgen.set_churn(0)
        pktgen.set_rate(WARMUP_RATE)
        pktgen.activate_warmup_mode()
        pktgen.start()

        self.log(f"Warming up DUT...")
        loss = 1
        previous_loss = None
        windows_without_progress = 0
        warmup_retries = -1
        while loss > MAX_ACCEPTABLE_LOSS:
            warmup_retries += 1
            if warmup_retries > MAX_WARMUP_RETRIES:
                return False

            measured_ports = set(tg_controller.broadcast_ports) | set(tg_controller.symmetric_ports)
            try:
                mac_old = tg_controller.get_port_stats_from_meta_table()
                sleep(WARMUP_TIME_SEC)
                mac_new = tg_controller.get_port_stats_from_meta_table()
                nb_rx_pkts, nb_tx_pkts = self._mac_pkt_deltas(mac_old, mac_new, measured_ports)
            except (InvalidWindow, SnapshotError) as e:
                self.log(f"[{warmup_retries:02}/{MAX_WARMUP_RETRIES:02}] Discarding warmup window: {e}")
                continue

            loss = (1 - nb_rx_pkts / nb_tx_pkts) if nb_tx_pkts else 1
            self.log(f"[{warmup_retries:02}/{MAX_WARMUP_RETRIES:02}] Warmup TX pkts: {nb_tx_pkts:,}, RX pkts: {nb_rx_pkts:,}, loss: {loss*100:.3f}%")

            if previous_loss is not None and loss > WARMUP_PLATEAU_RATIO * previous_loss:
                windows_without_progress += 1
            else:
                windows_without_progress = 0
            previous_loss = loss

            if give_up_on_plateau and loss > MAX_ACCEPTABLE_LOSS and windows_without_progress == WARMUP_PLATEAU_WINDOWS:
                self.log(f"The warm-up loss has stopped falling ({WARMUP_PLATEAU_WINDOWS + 1} windows around {loss*100:.3f}%)")
                return False

        return True

    def __find_stable_throughput(
        self,
        tg_controller: TofinoTGController,
        pktgen: Pktgen,
        churn: int,
        search_steps: int,
        restart_dut: Optional[Callable[[], None]],
        start_rate: Optional[int],
    ) -> ThroughputReport:
        self.log("Warming up ports...")
        self.warmup_ports(tg_controller, pktgen)
        sleep(REST_TIME_SEC)

        rate_lower = MIN_THROUGHPUT
        rate_upper = MAX_THROUGHPUT

        winner_report = ThroughputReport(
            requested_bps=0,
            pktgen_bps=0,
            pktgen_pps=0,
            dut_ingress_bps=0,
            dut_ingress_pps=0,
            dut_egress_bps=0,
            dut_egress_pps=0,
            loss=1,
        )

        current_rate = rate_upper if start_rate is None else min(start_rate, rate_upper)
        failed_upper_pps = None  # delivered load of the probe that set rate_upper
        start_step = START_RATE_FIRST_STEP  # with a start rate: how far the next rate is from this one

        warmup_has_passed = False
        dut_restarts = 0

        # We iteratively refine the bounds until the difference between them is less than the specified precision.
        for i in range(search_steps):
            # There's no point in continuing this search.
            if rate_upper == 0 or current_rate == 0:
                break

            self.log()
            self.log(f"[{i+1}/{search_steps}] Trying rate {current_rate:,} Mbps")

            while True:
                can_restart = restart_dut is not None and warmup_has_passed and dut_restarts < MAX_DUT_RESTARTS
                warmed_up = self._warm_up_dut(tg_controller, pktgen, give_up_on_plateau=can_restart)
                if warmed_up:
                    warmup_has_passed = True
                    break

                # The warm-up load is far below any NF's capacity, so a warm-up that passed
                # earlier in this search and no longer does means the DUT itself is broken, not
                # slow: overloading a pipe has left ports forwarding nothing until bf_switchd
                # restarted (tofino/experiments/resubmit-cost). Scoring the steps that follow
                # would report that damage as the NF's throughput.
                if not can_restart:
                    self.log("Max warmup retries reached! Power through...")
                    break
                assert restart_dut is not None

                dut_restarts += 1
                self.log(f"The warm-up passed before and no longer does: restarting the DUT ({dut_restarts}/{MAX_DUT_RESTARTS})")
                pktgen.stop()
                pktgen.deactivate_warmup_mode()
                restart_dut()
                self.warmup_ports(tg_controller, pktgen)
                sleep(REST_TIME_SEC)

            pktgen.deactivate_warmup_mode()
            pktgen.set_rate(current_rate)
            pktgen.set_churn(churn)
            sleep(REST_TIME_SEC)
            measured_ports = set(tg_controller.broadcast_ports) | set(tg_controller.symmetric_ports)
            # Traffic keeps flowing through the reads and into the next step's warmup: a pause
            # longer than the NF's expiration time would empty its state, and the warmup would then
            # spend passes reinstalling every flow. The window is therefore the time between the
            # two counter reads, measured on the switch host where the snapshots are taken.
            # A bad window is measured again rather than scored: scored, one became a passing probe
            # with negative throughput and another sent the search down to its floor.
            for attempt in range(1, MAX_WINDOW_ATTEMPTS + 1):
                try:
                    mac_old = tg_controller.get_port_stats_from_meta_table()
                    pktgen.reset_stats()
                    sleep(ITERATION_DURATION_SEC)
                    mac_new = tg_controller.get_port_stats_from_meta_table()
                    nb_rx_pkts, nb_tx_pkts = self._mac_pkt_deltas(mac_old, mac_new, measured_ports)
                    break
                except (InvalidWindow, SnapshotError) as e:
                    self.log(f"Discarding window {attempt}/{MAX_WINDOW_ATTEMPTS}: {e}")
            else:
                raise RuntimeError(f"No valid measurement window in {MAX_WINDOW_ATTEMPTS} attempts")

            window_sec = (mac_new.timestamp_ns - mac_old.timestamp_ns) / 1e9
            self.log(f"Window {window_sec:.3f} s")

            pktgen_stats = pktgen.get_stats()
            pktgen_nb_tx_pkts = pktgen_stats[0]
            pktgen_nb_tx_bytes = pktgen_stats[1]

            pkt_size_without_crc = pktgen_nb_tx_bytes / pktgen_nb_tx_pkts
            pkt_size_with_crc = pkt_size_without_crc + 4  # 4 bytes CRC
            pktgen_nb_tx_bits = pktgen_nb_tx_pkts * pkt_size_with_crc * 8

            # Derive DUT bit rates from the reliable MAC frame counts and the wire
            # packet size measured by pktgen (echo/forwarding preserves packet size).
            nb_tx_bits = nb_tx_pkts * pkt_size_with_crc * 8
            nb_rx_bits = nb_rx_pkts * pkt_size_with_crc * 8

            report = ThroughputReport(
                requested_bps=current_rate * 1_000_000,
                pktgen_bps=int(pktgen_nb_tx_bits / window_sec),
                pktgen_pps=int(pktgen_nb_tx_pkts / window_sec),
                dut_ingress_bps=int(nb_tx_bits / window_sec),
                dut_ingress_pps=int(nb_tx_pkts / window_sec),
                dut_egress_bps=int(nb_rx_bits / window_sec),
                dut_egress_pps=int(nb_rx_pkts / window_sec),
                loss=(1 - nb_rx_pkts / nb_tx_pkts) if nb_tx_pkts else 1,
            )

            tx_Gbps = report.dut_ingress_bps / 1e9
            tx_Mpps = report.dut_ingress_pps / 1e6

            rx_Gbps = report.dut_egress_bps / 1e9
            rx_Mpps = report.dut_egress_pps / 1e6

            self.log(f"Pktgen {report.pktgen_pps / 1e6:12.5f} Mpps {report.pktgen_bps / 1e9:12.5f} Gbps")
            self.log(f"TX     {nb_tx_pkts:12} pkts {tx_Mpps:12.5f} Mpps {tx_Gbps:12.5f} Gbps")
            self.log(f"RX     {nb_rx_pkts:12} pkts {rx_Mpps:12.5f} Mpps {rx_Gbps:12.5f} Gbps")
            self.log(f"Lost   {report.loss*100:.3f}% of packets")

            if report.loss > MAX_ACCEPTABLE_LOSS:
                rate_upper = current_rate
                failed_upper_pps = report.dut_ingress_pps

                if current_rate == MIN_THROUGHPUT:
                    self.log("Lower bound reached, stopping search.")
                    break

                if start_rate is not None and winner_report.dut_ingress_pps >= (1 - SATURATION_TOLERANCE) * failed_upper_pps:
                    self.log(
                        f"A rate that passed delivered {winner_report.dut_ingress_pps / 1e6:.1f} Mpps, this one failed at "
                        f"{failed_upper_pps / 1e6:.1f} Mpps: the rates in between are the same experiment, stopping search."
                    )
                    break

                if rate_lower == MIN_THROUGHPUT:
                    if start_rate is not None:
                        # Nothing has passed yet: go down from the start rate, a step twice as long each time.
                        current_rate = max(MIN_THROUGHPUT, int(current_rate * (1 - start_step)))
                        start_step *= 2
                        continue
                    # Initial phase, let's quickly find the correct order of magnitude
                    current_rate = int(current_rate / 10)
                    continue
            else:
                winner_report = report
                rate_lower = current_rate
                if current_rate == rate_upper:
                    break
                if failed_upper_pps is not None and report.dut_ingress_pps >= (1 - SATURATION_TOLERANCE) * failed_upper_pps:
                    self.log(
                        f"Delivered load saturated: {report.dut_ingress_pps / 1e6:.1f} Mpps at {current_rate:,} Mbps vs "
                        f"{failed_upper_pps / 1e6:.1f} Mpps at {rate_upper:,} Mbps; higher requested rates are the same experiment, stopping search."
                    )
                    break
                if start_rate is not None and failed_upper_pps is None:
                    # No rate has failed yet: go up from the start rate, a step twice as long each time.
                    current_rate = min(rate_upper, int(current_rate * (1 + start_step)) + 1)
                    start_step *= 2
                    continue

            current_rate = int((rate_upper + rate_lower) / 2)

        never_failed = failed_upper_pps is None and winner_report.requested_bps < MAX_THROUGHPUT * 1_000_000
        if start_rate is not None and never_failed:
            self.log(f"No rate failed within {search_steps} steps of {start_rate:,} Mbps: searching from the maximum rate instead")
            return self.__find_stable_throughput(tg_controller, pktgen, churn, search_steps, restart_dut, start_rate=None)

        self.log()
        self.log(f"Winner {winner_report.dut_egress_pps / 1e6:12.5f} Mpps {winner_report.dut_egress_bps / 1e9:12.5f} Gbps")

        return winner_report

    def find_stable_throughput(
        self,
        tg_controller: TofinoTGController,
        pktgen: Pktgen,
        churn: int,
        search_steps: int = DEFAULT_THROUGHPUT_SEARCH_STEPS,
        restart_dut: Optional[Callable[[], None]] = None,
        start_rate: Optional[int] = None,
    ) -> ThroughputReport:
        """`restart_dut` brings the DUT back to the state it had when the search started (program
        loaded, configured, ports enabled). With it, a search whose warm-up stops passing restarts
        the DUT and goes on; without it, it powers through as it always has.

        The search stops at a rate that passes while delivering within SATURATION_TOLERANCE of the
        load of one that failed. It starts at the maximum rate and halves its way there; given
        `start_rate` (Mbps, for instance where a neighbouring workload stopped) it starts there and
        moves away in steps that double, up while rates pass or down while they fail, then halves
        what is left. Same stopping rule, fewer rates far above what the DUT carries: for a program
        that such a load breaks until it restarts."""
        report = self.__find_stable_throughput(
            tg_controller=tg_controller,
            pktgen=pktgen,
            churn=churn,
            search_steps=search_steps,
            restart_dut=restart_dut,
            start_rate=start_rate,
        )

        # Not really a great ideia, because (1) we take longer to run experiments,
        # and (2) sometimes the application behaves so badly that we can't even pass the
        # warmup phase, and we get stuck in a loop. Might as well move on.

        # bogus_retry = 0
        # while report.requested_bps == 0:
        #     if bogus_retry > BOGUS_RETRIES:
        #         self.log("Bogus retry limit reached, stopping search.")
        #         break

        #     self.log("That was probably a bogus attempt, trying again...")

        #     report = self.__find_stable_throughput(
        #         tg_controller=tg_controller,
        #         pktgen=pktgen,
        #         churn=churn,
        #         search_steps=search_steps,
        #     )

        #     bogus_retry += 1

        return report


# An experiment repeated for several iterations under ExperimentTracker, which shows its progress.
class Sweep(Experiment):
    def run(self, step_progress: Progress, current_iter: int) -> None:
        raise NotImplementedError

    def run_many(self, progress: Progress, step_progress: Progress) -> None:
        # The live display shows only the experiment in progress; a finished one is printed once,
        # above it, and its bar is hidden, so the display keeps its height however many experiments
        # a sweep has (a live area taller than the terminal is cropped to "...").
        started = monotonic()
        task_id = progress.add_task("", total=self.iterations, name=self.name)
        for iter in range(self.iterations):
            self.run(step_progress, iter)
            progress.update(task_id, advance=1)

        progress.update(task_id, visible=False)
        minutes, seconds = divmod(int(monotonic() - started), 60)
        progress.console.print(f"[bold green]done[/] {self.name} ({minutes}m{seconds:02d}s)")


class ExperimentTracker:
    def __init__(self) -> None:
        self.overall_progress = Progress(
            TimeElapsedColumn(),
            BarColumn(),
            TimeRemainingColumn(),
            TextColumn("{task.description}"),
        )

        self.experiment_iters_progress = Progress(
            TextColumn("  "),
            TextColumn("[bold blue]{task.fields[name]}: " "{task.percentage:.0f}%"),
            BarColumn(),
            TimeRemainingColumn(),
            TextColumn("{task.description}"),
        )

        self.step_progress = Progress(
            TextColumn("  "),
            TimeElapsedColumn(),
            TextColumn("[bold purple]"),
            BarColumn(),
            TimeRemainingColumn(),
            TextColumn("{task.description}"),
        )

        self.progress_group = Group(
            self.overall_progress,
            self.experiment_iters_progress,
            self.step_progress,
        )

        self.experiments: list[Sweep] = []

    def add_experiment(self, experiment: Sweep) -> None:
        self.experiments.append(experiment)

    def add_experiments(self, experiments: list[Sweep]) -> None:
        self.experiments += experiments

    def run_experiments(self):
        with Live(self.progress_group):
            nb_exps = len(self.experiments)
            overall_task_id = self.overall_progress.add_task("", total=nb_exps)

            for i, exp in enumerate(self.experiments):
                description = f"[bold #AAAAAA]({i} of {nb_exps} experiments done, running {exp.name})"
                self.overall_progress.update(overall_task_id, description=description)
                exp.run_many(self.experiment_iters_progress, self.step_progress)
                self.overall_progress.update(overall_task_id, advance=1)

            self.overall_progress.update(overall_task_id, description="[bold green] All done!")
