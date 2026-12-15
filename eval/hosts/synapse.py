#!/usr/bin/env python3

from paramiko import ssh_exception

from pathlib import Path
from typing import Optional, Sequence, Union

import re

from .commands.remote import RemoteCommand
from .remote import RemoteHost

SYNAPSE_BENCH_CONTROLLER_PROMPT = "Sycon> "


class SynapseController:
    def __init__(
        self,
        hostname: str,
        repo: str,
        sde: str,
        tofino_version: int,
        log_file: Optional[str] = None,
        debug: bool = False,
    ) -> None:
        self.host = RemoteHost(hostname, log_file=log_file)
        self.repo = Path(repo)
        self.sde = Path(sde)
        self.tofino_version = tofino_version
        # Run the debug build, which logs what the controller does with every packet it is sent.
        # Far more output: only usable because the controller's channel is drained in the
        # background (see wait_ready), otherwise it fills the SSH window and the controller blocks.
        self.debug = debug
        self.controller_cmd: Optional[RemoteCommand] = None
        self.exe: Optional[str] = None
        self.compiled: set[Path] = set()  # sources built in this process; a source is built from scratch once

        self.host.test_connection()

        if not self.host.remote_dir_exists(self.repo):
            self.host.crash(f"Repo not found on remote host {self.host}")

        if not self.host.remote_dir_exists(self.sde):
            self.host.crash(f"SDE directory not found on remote host {self.sde}")

        self.ready = False

    def _clean(self, src: Path) -> None:
        if not self.host.remote_file_exists(src):
            self.host.crash(f"Unable to find file {src}")

        makefile = self.repo / "tofino" / "tools" / "Makefile"

        env_vars = " ".join(
            [
                f"SDE={self.sde}",
                f"SDE_INSTALL={self.sde}/install",
            ]
        )

        compilation_cmd = f"{env_vars} APP={src.stem} make -f {makefile} clean"
        cmd = self.host.run_command(compilation_cmd, dir=src.parent)
        cmd.watch()
        code = cmd.recv_exit_status()

        if code != 0:
            self.host.crash(f"Controller cleanup failed.")

    def _compile(self, src: Path) -> None:
        # Cleanup first, always recompile from scratch.
        self._clean(src)

        if not self.host.remote_file_exists(src):
            self.host.crash(f"Unable to find file {src}")

        makefile = self.repo / "tofino" / "tools" / "Makefile"

        env_vars = " ".join(
            [
                f"SDE={self.sde}",
                f"SDE_INSTALL={self.sde}/install",
            ]
        )

        compilation_cmd = f"{env_vars} APP={src.stem} make -f {makefile} controller -j"
        cmd = self.host.run_command(compilation_cmd, dir=src.parent)
        cmd.watch()
        code = cmd.recv_exit_status()

        if code != 0:
            self.host.crash(f"Controller compilation failed (app={src.stem}).")

    def launch(
        self,
        src_in_repo: Union[str, Path],
        ports: list[int],
        extra_args: Sequence[tuple[str, Union[str, int, float]]] = (),
    ) -> None:
        src_path = self.repo / src_in_repo
        if src_path not in self.compiled:
            self._compile(src_path)
            self.compiled.add(src_path)

        # The build script generates an executable with the same name as the source file
        # but without the extension.
        self.exe = src_path.stem

        build = "debug" if self.debug else "release"
        cmd = f"sudo -E ./build/{build}/{self.exe}"
        cmd += f" --tna {self.tofino_version}"
        cmd += f" --wait-ports"
        cmd += f" --bench"
        cmd += f" --ports {' '.join(map(str, ports))}"

        for extra_arg in extra_args:
            cmd += f" {extra_arg[0]} {extra_arg[1]}"

        self.ready = False
        self.controller_cmd = self.host.run_command(cmd, dir=src_path.parent)

    def relaunch_and_wait(
        self,
        src_in_repo: Union[str, Path],
        ports: list[int],
        extra_args: Sequence[tuple[str, Union[str, int, float]]] = (),
    ):
        self.stop()
        self.launch(
            src_in_repo=src_in_repo,
            ports=ports,
            extra_args=extra_args,
        )
        self.wait_ready()

    def wait_ready(self) -> None:
        # Wait for the controller to be ready.
        # It prints the message "Controller is running." when it's ready.

        if self.ready:
            # We already checked that it's ready
            return

        if self.controller_cmd is None:
            raise RuntimeError("Controller not started")

        self.controller_cmd.watch(
            stop_pattern=SYNAPSE_BENCH_CONTROLLER_PROMPT,
        )

        if self.controller_cmd.exit_status_ready():
            self.host.crash("Controller exited unexpectedly")

        # From here until quit() nothing else reads the controller's output, so keep draining it in
        # the background: otherwise a controller that logs per packet fills the SSH channel, blocks
        # in write(), and stops serving packets in the middle of the experiment -- and none of what
        # it printed reaches its log. run_console_commands() pauses this around `stats` and `reset`.
        self.controller_cmd.spawn_output_reader_thread()

        self.ready = True

    def send_usr1_signal(self) -> Optional[str]:
        if self.controller_cmd is None:
            return None

        cmd = f"sudo killall -SIGUSR1 {self.exe}"

        # Same bargain as run_console_commands: the signal is sent only once the reader has
        # stopped, so the reply can only land on the channel, and the caller need not know it exists.
        was_reading_in_background = self.controller_cmd.is_reading_output_in_background()
        if was_reading_in_background:
            self.controller_cmd.stop_output_reader_thread()

        try:
            # Flush stdout and stderr before running the new command
            self.controller_cmd.flush()

            output = ""
            while len(output) == 0:
                self.host.run_command(cmd)
                output = self.controller_cmd.watch(
                    stop_pattern="~~~ USR1 signal processing done ~~~",
                    timeout=5,
                )
        finally:
            if was_reading_in_background:
                self.controller_cmd.spawn_output_reader_thread()

        return output

    def get_port_stats(self) -> dict[int, tuple[int, int]]:
        assert self.ready
        assert self.controller_cmd

        output = self.controller_cmd.run_console_commands(
            commands=["stats"],
            console_pattern=SYNAPSE_BENCH_CONTROLLER_PROMPT,
        )

        output_split = output.rstrip().split(" ")
        assert output_split[0] == "STATS"

        stats = {}
        for entry in output_split[1:]:
            if "\n" in entry:
                break

            entry_split = entry.split(":")
            assert len(entry_split) == 3
            port = int(entry_split[0])
            rx = int(entry_split[1])
            tx = int(entry_split[2])
            stats[port] = (rx, tx)

        return stats

    def get_cpu_stats(self) -> tuple[int, int, int, int]:
        assert self.ready
        assert self.controller_cmd

        output = self.controller_cmd.run_console_commands(
            commands=["cpu"],
            console_pattern=SYNAPSE_BENCH_CONTROLLER_PROMPT,
        )

        result = re.search(r"CPU (\d+) (\d+) (\d+) (\d+)", output)
        if not result:
            self.host.crash(f"No CPU stats in the controller's answer: {output!r}")
        assert result

        return int(result.group(1)), int(result.group(2)), int(result.group(3)), int(result.group(4))

    def reset_port_stats(self) -> None:
        assert self.ready
        assert self.controller_cmd

        self.controller_cmd.run_console_commands(
            commands=["reset"],
            console_pattern=SYNAPSE_BENCH_CONTROLLER_PROMPT,
        )

    def quit(self) -> None:
        self.host.log("Quitting controller...")

        if not self.ready:
            self.host.log("Tried quitting, but controller is not running. Ignoring request.")
            return

        assert self.ready, "Controller is not ready to quit"
        assert self.controller_cmd, "Controller command is None"

        # Stop the reader for good before quitting, so run_console_commands does not restart it
        # against a channel that is about to close.
        self.controller_cmd.stop_output_reader_thread()
        self.controller_cmd.run_console_commands(commands=["quit"])
        self.host.log("Controller terminated successfully.")

        self.ready = False
        self.controller_cmd = None

    def get_cpu_counters(self) -> Optional[tuple[int, int, int]]:
        output = self.send_usr1_signal()

        if not output:
            return None

        result = re.search(r".*In:\s+(\d+)\nCPU:\s+(\d+)\nTotal:\s+(\d+).*", output)

        if not result:
            self.host.crash("Asked for CPU counters but information not found on controller output")

        assert result

        in_pkts = int(result.group(1))
        cpu_pkts = int(result.group(2))
        total_pkts = int(result.group(3))

        return in_pkts, cpu_pkts, total_pkts

    def stop(self):
        self.host.log("Stopping controller...")

        # Also on this path: stop() is how a failed run tears the controller down, and a reader
        # thread left behind would keep holding the channel.
        if self.controller_cmd:
            self.controller_cmd.stop_output_reader_thread()

        if not self.exe:
            self.host.log("Requested stopping controller, but no executable found. Ignoring request.")
            return

        self.host.run_command(f"sudo killall {self.exe}").watch()
        self.host.log("Controller killed successfully.")

        self.ready = False
        self.controller_cmd = None

    def __del__(self):
        self.host.log("Controller destructor called, stopping controller if running...")
        try:
            self.stop()
        except ssh_exception.SSHException:
            # The ssh session is closed.
            pass
