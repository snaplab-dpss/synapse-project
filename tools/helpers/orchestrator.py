#!/usr/bin/env python3

# allow 3.9+ annotation syntax (dict[...], list[...]) on Python 3.8 (tofino2)
from __future__ import annotations

import os
import shutil
import subprocess
import time
import humanize
import asyncio
import rich
import graphviz
import signal

from asyncio.subprocess import PIPE, STDOUT, Process
from datetime import timedelta
from pathlib import Path
from typing import Optional

from helpers.commands import build_command_arguments
from helpers.console import print_warning

SPAWN_COLOR = "cyan"
DONE_COLOR = "green"
SKIP_COLOR = "yellow"
ERROR_COLOR = "red"
DEBUG_COLOR = "white"
ABORT_COLOR = "magenta"

NOW = time.strftime("%Y%m%d-%H%M%S")

_GIB = 1024**3

_MEMORY_BUDGET_SHARE = 0.75
_MEMORY_ADMISSION_SHARE = 0.85
_ADMISSION_POLL_SEC = 1
_DEFAULT_TASK_MEMORY_GIB = 1.0


class Task:
    def __init__(
        self,
        name: str,
        cmd: str,
        env_vars: dict[str, str] = {},
        cwd: Optional[Path] = None,
        # Run cmd through /bin/sh, for globs; otherwise it is split on spaces and executed directly.
        shell: bool = False,
        memory_gib: float = _DEFAULT_TASK_MEMORY_GIB,
        memory_limit_gib: Optional[float] = None,
        timeout_sec: Optional[float] = None,
        # Relations with other tasks
        next: list["Task"] = [],
        # File dependencies
        files_consumed: list[Path] | list[str] = [],
        files_produced: list[Path] | list[str] = [],
        # Execution options
        skip_execution: bool = False,
        ignore_skip_if_already_produced: bool = False,
        # Metadata
        show_cmds_output: bool = False,
        show_cmds: bool = False,
        silence: bool = False,
    ):
        self.id = "_".join(name.split(" "))
        self.name = name
        self.cmd = cmd
        self.env_vars = env_vars
        self.cwd = cwd
        self.shell = shell
        self.memory_gib = memory_gib
        self.memory_limit_gib = memory_limit_gib
        self.timeout_sec = timeout_sec

        self.prev = set()
        self.next = set(next)

        self.files_consumed = set([Path(f) for f in files_consumed])
        self.files_produced = set([Path(f) for f in files_produced])

        self.skip_execution = skip_execution
        self.ignore_skip_if_already_produced = ignore_skip_if_already_produced

        self.show_cmds_output = show_cmds_output
        self.show_cmds = show_cmds
        self.silence = silence

        self.done = False
        self.process: Optional[Process] = None

        for next_task in self.next:
            next_task.prev.add(self)

    def __eq__(self, other: "Task"):
        if not isinstance(other, Task):
            return False
        if self.id != other.id:
            return False
        if self.cmd != other.cmd:
            return False
        if self.cwd != other.cwd:
            return False
        if self.env_vars != other.env_vars:
            return False
        return True

    def __hash__(self):
        return hash((self.name, self.cmd, frozenset(self.env_vars.items()), self.cwd))

    def __repr__(self):
        return f"Task(id={self.id})"

    def log(self, msg: str, color: Optional[str] = None):
        if self.silence and color != ERROR_COLOR:
            return

        prefix = ""
        suffix = ""
        if color:
            prefix = f"[{color}]"
            suffix = f"[/{color}]"

        rich.print(f"{prefix}\\[{self.name}] {msg}{suffix}", flush=True)

    def log_failed_cmd(self, retcode: int):
        filename = f"failed-cmds-{NOW}.txt"
        with open(filename, "a") as f:
            f.write(f"retcode={retcode},cmd={self.cmd}\n")

    def is_ready(self) -> bool:
        for prev_task in self.prev:
            if not prev_task.done:
                return False
        return True

    def _start(self):
        self.start_time = time.perf_counter()

    def _end(self):
        self.done = True
        self.end_time = time.perf_counter()
        self.elapsed_time = self.end_time - self.start_time

    async def _run(
        self,
        skip_if_already_produced: bool = True,
        memory_group: Optional[_MemoryGroup] = None,
    ) -> bool:
        if self.done:
            self.log("already executed, skipping", color=SKIP_COLOR)
            return True

        if self.show_cmds and not self.silence:
            flattened_env_vars = " ".join([f"{k}={v}" for k, v in self.env_vars.items()])
            print(f"[{self.name}] {flattened_env_vars} {self.cmd}")

        if self.skip_execution:
            self.log("skipping execution", color=SKIP_COLOR)
            return True

        for file in self.files_consumed:
            if not file.exists():
                self.log(
                    f"consumed file '{file}' does not exist, skipping execution", color=ERROR_COLOR
                )
                return True

        all_files_produced = len(self.files_produced) > 0 and all(
            [file.exists() for file in self.files_produced]
        )
        if (
            not self.ignore_skip_if_already_produced
            and all_files_produced
            and skip_if_already_produced
        ):
            self.log("all product files already exist, skipping execution", color=SKIP_COLOR)
            return True

        self.log("spawning", color=SPAWN_COLOR)

        try:
            env = {**self.env_vars, **dict(list(os.environ.items()))}
            argv = (
                build_command_arguments("/bin/sh -c {script}", script=self.cmd)
                if self.shell
                else self.cmd.split(" ")
            )
            if memory_group is not None:
                argv = memory_group.confine(argv, self.memory_limit_gib)
            process = await asyncio.create_subprocess_exec(
                *argv,
                stdout=PIPE,
                stderr=STDOUT,
                bufsize=0,
                cwd=self.cwd,
                env=env,
                start_new_session=True,
            )

            assert process, "Process creation failed"
            self.process = process

            try:
                stdout_data, _ = await asyncio.wait_for(
                    process.communicate(), timeout=self.timeout_sec
                )
            except asyncio.TimeoutError:
                self.kill()
                await process.wait()
                self.log(f"killed after {self.timeout_sec:.0f} s", color=ERROR_COLOR)
                self.log_failed_cmd(-signal.SIGKILL)
                return False
            except asyncio.CancelledError:
                self.kill()
                raise
            stdout = stdout_data.decode().strip() if stdout_data else ""

            assert process.returncode is not None, "Process return code is None"

            if (
                process.returncode == -signal.SIGKILL
                and memory_group is not None
                and memory_group.enforced
            ):
                exceeded_limit_text = (
                    f"its memory limit of {self.memory_limit_gib:g} GiB"
                    if self.memory_limit_gib is not None
                    else "the run's memory budget"
                )
                self.log(f"killed: over {exceeded_limit_text}", color=ERROR_COLOR)
                self.log_failed_cmd(process.returncode)
                return False

            if process.returncode < 0:
                self.log(f"terminated by signal {-process.returncode}", color=ABORT_COLOR)
                if process.returncode not in [-signal.SIGINT]:
                    self.log_failed_cmd(process.returncode)
                return False

            if process.returncode != 0 or self.show_cmds_output:
                if process.returncode != 0:
                    self.log(f"failed with return code {process.returncode}", color=ERROR_COLOR)
                    self.log("command:", color=ERROR_COLOR)
                    print(self.cmd)
                    self.log("output:", color=ERROR_COLOR)
                    print(stdout)
                    self.log_failed_cmd(process.returncode)
                    return False
                elif not self.silence:
                    print(stdout)
        except asyncio.CancelledError:
            self.log("task was cancelled", color=ERROR_COLOR)
            return False
        except Exception as e:
            self.log(f"error while executing command: {e}", color=ERROR_COLOR)
            return False

        return True

    def kill(self):
        if self.process is not None and self.process.returncode is None:
            try:
                os.killpg(self.process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

    async def run(
        self,
        skip_if_already_produced: bool = True,
        memory_group: Optional[_MemoryGroup] = None,
    ) -> bool:
        self._start()
        success = await self._run(skip_if_already_produced, memory_group)
        self._end()

        if success:
            missing_product_files = [f for f in self.files_produced if not f.exists()]
            if missing_product_files:
                missing = ", ".join(str(f) for f in missing_product_files)
                self.log(f"some produced files are missing: {missing}", color=ERROR_COLOR)
                success = False
            else:
                delta = timedelta(seconds=self.elapsed_time)
                self.log(
                    f"done ({humanize.precisedelta(delta, minimum_unit='milliseconds')})",
                    color=DONE_COLOR,
                )

        return success

    def dump_execution_plan(self, indent: int = 0):
        rich.print("  " * indent + f"{self}")
        for next_task in self.next:
            next_task.dump_execution_plan(indent + 1)


class Orchestrator:
    def __init__(self, tasks: list[Task] = []):
        self.initial_tasks: set[Task] = set()
        self.files_to_producers: dict[Path, Task] = {}
        self.total_elapsed_time: timedelta = timedelta(0)
        self.memory_group: Optional[_MemoryGroup] = None
        self.running: set[Task] = set()
        self.stopping = False

        pending_tasks = set(tasks)
        while pending_tasks:
            task = pending_tasks.pop()
            self.add_task(task)
            pending_tasks.update(task.next)

    def add_task(self, task: Task):
        for file in task.files_produced:
            if file in self.files_to_producers:
                producer = self.files_to_producers[file]
                assert (
                    producer == task
                ), f"File {file} is already produced by another task: {producer.name}"
            self.files_to_producers[file] = task

        for file in task.files_consumed:
            if file in self.files_to_producers:
                task.prev.add(self.files_to_producers[file])
                self.files_to_producers[file].next.add(task)

        if len(task.prev) == 0:
            self.initial_tasks.add(task)

    def get_all_tasks(self) -> set[Task]:
        all_tasks = set()

        next_tasks = set(self.initial_tasks)
        while next_tasks:
            task = next_tasks.pop()
            all_tasks.add(task)
            next_tasks.update(task.next)

        return all_tasks

    def size(self) -> int:
        return len(self.get_all_tasks())

    def visualize(self, dot_file: Optional[str | Path] = None):
        dot = graphviz.Digraph(comment="Execution Plan", format="pdf")
        initial_graph = graphviz.Digraph(name="cluster_0", comment="Initial Tasks")
        final_graph = graphviz.Digraph(name="cluster_1", comment="Final Tasks")

        dot.attr(kw="graph", rankdir="LR")
        dot.attr(kw="node", style="filled", shape="box")
        initial_graph.attr(label="Initial Tasks")
        final_graph.attr(label="Final Tasks")

        assert initial_graph, "Failed to create subgraph for initial tasks"

        all_tasks = self.get_all_tasks()

        for task in all_tasks:
            color = SPAWN_COLOR if not task.skip_execution else SKIP_COLOR

            if task in self.initial_tasks:
                initial_graph.node(task.id, label=task.name, fillcolor=color)
            elif len(task.next) == 0:
                final_graph.node(task.id, label=task.name, fillcolor=color)
            else:
                dot.node(task.id, label=task.name, fillcolor=color)

        dot.subgraph(initial_graph)
        dot.subgraph(final_graph)

        for task in all_tasks:
            for next_task in task.next:
                dot.edge(task.id, next_task.id)

        if not dot_file:
            dot_file = Path("/tmp") / f"execution_plan_{int(time.time())}.dot"
            print(f"Saving execution plan to {dot_file}")

        dot.render(dot_file)

    async def _admit(self, task: Task):
        assert self.memory_group is not None
        # A task that has just started has not taken its memory yet: what the running tasks are
        # expected to need counts when it is more than what the kernel reports. One task always
        # runs, however large.
        admission_limit_gib = self.memory_group.budget_gib * _MEMORY_ADMISSION_SHARE
        while self.running and not self.stopping:
            expected_gib = sum(running_task.memory_gib for running_task in self.running)
            in_use_gib = max(self.memory_group.get_usage_gib(), expected_gib)
            available_gib = _get_available_memory_gib() - max(
                0.0, expected_gib - self.memory_group.get_usage_gib()
            )
            if (
                in_use_gib + task.memory_gib <= admission_limit_gib
                and available_gib - task.memory_gib >= self.memory_group.reserve_gib
            ):
                break
            await asyncio.sleep(_ADMISSION_POLL_SEC)
        self.running.add(task)

    async def _worker(
        self,
        queue: asyncio.LifoQueue,
        skip_if_already_produced: bool,
    ):
        task: Optional[Task] = None

        while True:
            try:
                task = await queue.get()
                if task is None:
                    break

                assert isinstance(task, Task), f"Expected Task instance, got {type(task)}"

                if self.stopping:
                    continue

                await self._admit(task)
                start = time.perf_counter()
                try:
                    success = await task.run(skip_if_already_produced, self.memory_group)
                finally:
                    self.running.discard(task)
                end = time.perf_counter()
                delta = timedelta(seconds=end - start)
                self.total_elapsed_time += delta

                if success:
                    for next_task in task.next:
                        if next_task.is_ready():
                            await queue.put(next_task)
            except Exception as e:
                rich.print(f"[{ERROR_COLOR}]Error in worker: {e}[/{ERROR_COLOR}]")
                pass
            finally:
                queue.task_done()

    async def _run(
        self,
        skip_if_already_produced: bool,
        max_concurrent_tasks: int = -1,
    ):
        queue = asyncio.LifoQueue()
        loop = asyncio.get_running_loop()
        shutdown_event = asyncio.Event()

        if max_concurrent_tasks <= 0:
            max_concurrent_tasks = os.cpu_count() or 8

        def handle_sigint():
            shutdown_event.set()
            self.stopping = True
            for running_task in list(self.running):
                running_task.kill()

        if hasattr(signal, "SIGINT"):
            loop.add_signal_handler(signal.SIGINT, handle_sigint)
        if hasattr(signal, "SIGTERM"):
            loop.add_signal_handler(signal.SIGTERM, handle_sigint)

        for task in self.initial_tasks:
            await queue.put(task)

        async_tasks = []
        for _ in range(max_concurrent_tasks):
            task = asyncio.create_task(self._worker(queue, skip_if_already_produced))
            async_tasks.append(task)

        await queue.join()

        for task in async_tasks:
            task.cancel()

        await asyncio.gather(*async_tasks, return_exceptions=True)

    def run(
        self,
        skip_if_already_produced: bool = True,
        max_concurrent_tasks: int = -1,
        memory_budget_gib: Optional[float] = None,
    ):
        if memory_budget_gib is None:
            memory_budget_gib = _MEMORY_BUDGET_SHARE * _get_available_memory_gib()
        self.memory_group = _MemoryGroup(memory_budget_gib)
        if self.memory_group.enforced:
            rich.print(f"Memory budget:    {memory_budget_gib:.0f} GiB, held by the kernel")
        else:
            rich.print(f"Memory budget:    {memory_budget_gib:.0f} GiB")
            print_warning(
                "no control group to hold the memory budget:"
                " tasks are admitted by their expected memory only"
            )

        start = time.perf_counter()
        try:
            asyncio.run(self._run(skip_if_already_produced, max_concurrent_tasks))
        finally:
            self.memory_group.close()
        end = time.perf_counter()

        delta = timedelta(seconds=end - start)

        execution_time = humanize.precisedelta(delta, minimum_unit="milliseconds")
        tasks_time = humanize.precisedelta(self.total_elapsed_time, minimum_unit="milliseconds")
        rich.print(f"[{DONE_COLOR}]Execution time:   {execution_time}[/{DONE_COLOR}]")
        rich.print(f"[{DONE_COLOR}]Total tasks time: {tasks_time}[/{DONE_COLOR}]")

    def dump_execution_plan(self):
        for task in self.initial_tasks:
            task.dump_execution_plan()


def _get_available_memory_gib() -> float:
    with open("/proc/meminfo", encoding="ascii") as f:
        for line in f:
            if line.startswith("MemAvailable:"):
                return int(line.split()[1]) * 1024 / _GIB
    return 0.0


class _MemoryGroup:
    def __init__(self, budget_gib: float):
        self.budget_gib = budget_gib
        self.reserve_gib = max(0.0, _get_available_memory_gib() - budget_gib)
        self.slice = f"batch-{os.getpid()}.slice"
        self.usage_file: Optional[Path] = None

        if shutil.which("systemd-run") is None or shutil.which("systemctl") is None:
            return
        start_slice_command = build_command_arguments(
            "systemctl --user start {slice}", slice=self.slice
        )
        limit_slice_command = build_command_arguments(
            "systemctl --user set-property --runtime {slice}"
            " MemoryMax={budget_bytes} MemorySwapMax=0",
            slice=self.slice,
            budget_bytes=int(budget_gib * _GIB),
        )
        show_slice_command = build_command_arguments(
            "systemctl --user show --property=ControlGroup --value {slice}", slice=self.slice
        )
        started = subprocess.run(start_slice_command, capture_output=True, check=False)
        limited = subprocess.run(limit_slice_command, capture_output=True, check=False)
        shown = subprocess.run(show_slice_command, capture_output=True, text=True, check=False)
        usage_file = Path("/sys/fs/cgroup") / shown.stdout.strip().lstrip("/") / "memory.current"
        if (
            started.returncode == 0
            and limited.returncode == 0
            and shown.stdout.strip()
            and usage_file.exists()
        ):
            self.usage_file = usage_file

    @property
    def enforced(self) -> bool:
        return self.usage_file is not None

    def get_usage_gib(self) -> float:
        if self.usage_file is None:
            return 0.0
        try:
            return int(self.usage_file.read_text()) / _GIB
        except (OSError, ValueError):
            return 0.0

    def confine(self, cmd: list[str], limit_gib: Optional[float]) -> list[str]:
        if not self.enforced:
            return cmd
        task_limit = [] if limit_gib is None else [f"--property=MemoryMax={int(limit_gib * _GIB)}"]
        return build_command_arguments(
            "systemd-run --user --scope --quiet --collect --slice={slice}"
            " --property=MemorySwapMax=0 {task_limit} -- {command}",
            slice=self.slice,
            task_limit=task_limit,
            command=cmd,
        )

    def close(self) -> None:
        if self.enforced:
            subprocess.run(
                build_command_arguments("systemctl --user stop {slice}", slice=self.slice),
                capture_output=True,
                check=False,
            )
