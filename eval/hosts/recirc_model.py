#!/usr/bin/env python3

from pathlib import Path
from typing import Optional

from .remote import RemoteHost

APP_NAME = "recirc-model"

# Each call normally takes about a second; the setup's port bring-up is the slowest.
CALL_TIMEOUT_SEC = 60
CALL_ATTEMPTS = 3
# What coreutils' timeout exits with when it killed the command: SIGTERM, then -k's SIGKILL.
TIMEOUT_EXIT_STATUSES = (124, 137)


class RecircModelController:
    """Drives tofino/testbed/recirc-model/recirc-model.py on the DUT, against a bf_switchd already running recirc-model.p4."""

    def __init__(
        self,
        hostname: str,
        repo: str,
        sde: str,
        log_file: Optional[str] = None,
    ) -> None:
        self.host = RemoteHost(hostname, log_file=log_file)
        self.repo = Path(repo)
        self.sde = Path(sde)

        self.host.test_connection()

        if not self.host.remote_dir_exists(self.repo):
            self.host.crash(f"Repo not found on remote host {self.host}")

        sde_install = self.sde / "install"
        python_path: Optional[str] = None
        for sde_python_packages in self.host.find("site-packages", sde_install):
            if self.host.remote_dir_exists(sde_python_packages / "tofino"):
                python_path = f"{sde_python_packages / 'tofino'}:{sde_python_packages}"
                break

        if python_path is None:
            self.host.crash("Unable to find SDE python packages")

        self.env_vars = f"SDE={self.sde} SDE_INSTALL={sde_install} PYTHONPATH={python_path}"

    def _run(self, args: str) -> str:
        # A gRPC call to bf_switchd has hung forever once in ~1000 calls (2026-12-03), stalling a
        # whole sweep: every operation is idempotent, so a stuck one is killed and run again.
        status: Optional[int] = None
        for attempt in range(1, CALL_ATTEMPTS + 1):
            cmd = self.host.run_command(
                f"timeout -k 5 {CALL_TIMEOUT_SEC} env {self.env_vars} ./{APP_NAME}.py {args}",
                dir=self.repo / "tofino" / "testbed" / APP_NAME,
            )
            output = cmd.watch()
            self.host.log(output)
            status = cmd.recv_exit_status()
            if status == 0:
                return output
            if status not in TIMEOUT_EXIT_STATUSES:
                break
            self.host.log(f"{APP_NAME}.py {args} timed out after {CALL_TIMEOUT_SEC}s (attempt {attempt}/{CALL_ATTEMPTS})")
        self.host.crash(f"{APP_NAME}.py {args} exited with code {status}.")

    def setup(self, routes: list[tuple[int, int]], enable: list[int] = []) -> None:
        """Route each input to its output; bring the `enable` ports up first."""
        enable_args = f"--enable {' '.join(map(str, enable))}" if enable else ""
        route_args = " ".join(f"--route {i} {o}" for i, o in routes)
        self._run(f"setup {enable_args} {route_args}")

    def set_fractions(self, s0: float, s1: float) -> None:
        self._run(f"fractions --s0 {s0} --s1 {s1}")

    def clear_departures(self) -> None:
        self._run("departures --clear")

    def get_departures(self) -> dict[int, int]:
        """Trips through the recirculation port -> packets that left after that many."""
        departures = {}
        for line in self._run("departures").splitlines():
            parts = line.strip().split(":")
            if len(parts) == 2 and all(p.isdigit() for p in parts):
                departures[int(parts[0])] = int(parts[1])
        return departures
