#!/usr/bin/env python3

from pathlib import Path
from typing import Optional

from .remote import RemoteHost
from .commands.remote import RemoteCommand
from .switch import SwitchBase

APP_NAME = "netbeacon"


class NetBeacon(SwitchBase):
    def __init__(
        self,
        hostname: str,
        repo: str,
        sde: str,
        tofino_version: int,
        log_file: Optional[str] = None,
    ) -> None:
        self.app_name = APP_NAME
        super().__init__(hostname, repo, sde, tofino_version, log_file)

    def install(self) -> None:
        src_in_repo = Path("tofino") / "experts" / self.app_name / "p4" / f"{self.app_name}.p4"
        self._install(src_in_repo)

    def launch(self) -> None:
        self._launch(self.app_name)


# Runs tofino/experts/netbeacon/netbeacon.py on the switch: setup() brings up the ports and installs the
# models, then launch_learning() keeps it running as upstream's controller does, installing the
# class of every flow the data plane determines.
class NetBeaconController:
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
        self.app_name = APP_NAME
        self.learning_cmd: Optional[RemoteCommand] = None

        sde_install = f"{self.sde}/install"
        python_path: Optional[str] = None

        self.host.test_connection()

        if not self.host.remote_dir_exists(self.repo):
            self.host.crash(f"Repo not found on remote host {self.host}")

        sde_python_packages_options = self.host.find("site-packages", Path(sde_install))
        for sde_python_packages in sde_python_packages_options:
            self.host.log(f"Found SDE python packages candidate in {sde_python_packages}")
            tofino_packages = sde_python_packages / "tofino"
            if self.host.remote_dir_exists(tofino_packages):
                self.host.log(f"Candidate chosen!")
                python_path = f"{tofino_packages}:{sde_python_packages}"
                break

        if python_path is None:
            self.host.crash("Unable to find SDE python packages")

        self.env_vars = " ".join(
            [
                f"SDE={self.sde}",
                f"SDE_INSTALL={sde_install}",
                f"PYTHONPATH={python_path}",
            ]
        )

        self.target_dir = self.repo / "tofino" / "experts" / self.app_name

    def setup(self) -> None:
        command = self.host.run_command(f"{self.env_vars} ./{self.app_name}.py", dir=self.target_dir)
        command.watch()
        code = command.recv_exit_status()

        if code != 0:
            self.host.crash(f"{self.app_name} controller exited with code != 0.")
            exit(1)

    def launch_learning(self) -> None:
        self.kill_learning()
        self.learning_cmd = self.host.run_command(f"{self.env_vars} ./{self.app_name}.py --learn", dir=self.target_dir)
        self.learning_cmd.watch(stop_pattern="Learning determined flows")

        if self.learning_cmd.exit_status_ready():
            self.host.crash(f"{self.app_name} controller (--learn) exited unexpectedly.")

        # It logs every determined flow: keep draining its output, or it blocks writing to a full
        # SSH channel and stops installing flows.
        self.learning_cmd.spawn_output_reader_thread()

    def kill_learning(self) -> None:
        if self.learning_cmd is not None:
            self.learning_cmd.stop_output_reader_thread()
            self.learning_cmd = None
        # The bracket keeps pkill from matching the shell that runs it.
        self.host.run_command(f"pkill -f '[{self.app_name[0]}]{self.app_name[1:]}.py --learn'").recv_exit_status()
