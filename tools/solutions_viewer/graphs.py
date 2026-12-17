"""Dot files drawn as SVG, kept compressed for as long as the file doesn't change."""

import gzip
import subprocess
import threading
from collections import OrderedDict
from pathlib import Path

MAX_CACHED_BYTES = 256 * 1024 * 1024
MAX_CONCURRENT_RENDERS = 4
RENDER_TIMEOUT_SEC = 180


class RenderError(Exception):
    pass


class GraphRenderer:
    def __init__(self) -> None:
        self.cache: OrderedDict[tuple[Path, int], bytes] = OrderedDict()
        self.cached_bytes = 0
        self.lock = threading.Lock()
        self.renders: dict[tuple[Path, int], threading.Lock] = {}
        self.slots = threading.BoundedSemaphore(MAX_CONCURRENT_RENDERS)

    def render(self, dot_file: Path) -> bytes:
        """The graph's SVG, gzipped."""
        key = (dot_file, dot_file.stat().st_mtime_ns)
        with self.lock:
            render_lock = self.renders.setdefault(key, threading.Lock())

        with render_lock:
            with self.lock:
                if key in self.cache:
                    self.cache.move_to_end(key)
                    return self.cache[key]

            with self.slots:
                svg = gzip.compress(self._run_dot(dot_file), compresslevel=5)

            with self.lock:
                self.cache[key] = svg
                self.cached_bytes += len(svg)
                while self.cached_bytes > MAX_CACHED_BYTES and len(self.cache) > 1:
                    self.cached_bytes -= len(self.cache.popitem(last=False)[1])
            return svg

    def _run_dot(self, dot_file: Path) -> bytes:
        try:
            result = subprocess.run(["dot", "-Tsvg", str(dot_file)], capture_output=True, timeout=RENDER_TIMEOUT_SEC)
        except FileNotFoundError:
            raise RenderError("Graphviz is not installed: dot not found")
        except subprocess.TimeoutExpired:
            raise RenderError(f"Graphviz took more than {RENDER_TIMEOUT_SEC} s")
        if result.returncode != 0:
            raise RenderError(result.stderr.decode(errors="replace").strip() or f"dot exited with code {result.returncode}")
        return result.stdout
