#!/usr/bin/env python3

import argparse
import gzip
import json
import socket
import sys
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlsplit

from solutions_viewer.evaluation import get_evaluation
from solutions_viewer.graphs import GraphRenderer, RenderError
from solutions_viewer.solutions import GRAPHS, SolutionsDirectory, to_dict

CURRENT_DIR = Path(__file__).resolve().parent
PROJECT_DIR = CURRENT_DIR.parent
STATIC_DIR = CURRENT_DIR / "solutions_viewer" / "static"

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 8000
ALL_INTERFACES = "0.0.0.0"

CONTENT_TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8", ".js": "text/javascript; charset=utf-8"}


def get_static_file(path: str) -> Path | None:
    """A file of the page itself: only the static directory's own files, by name."""
    name = "index.html" if path == "/" else path.removeprefix("/")
    file = STATIC_DIR / name
    is_ours = "/" not in name and file.suffix in CONTENT_TYPES and file.is_file()
    return file if is_ours else None


class SolutionsServer(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, address: tuple[str, int], directory: Path) -> None:
        super().__init__(address, RequestHandler)
        self.solutions = SolutionsDirectory(directory)
        self.graphs = GraphRenderer()


class RequestHandler(BaseHTTPRequestHandler):
    server: SolutionsServer
    protocol_version = "HTTP/1.1"

    def do_GET(self) -> None:
        path = unquote(urlsplit(self.path).path)
        try:
            static_file = get_static_file(path)
            if static_file:
                self._send(static_file.read_bytes(), CONTENT_TYPES[static_file.suffix])
            elif path == "/api/solutions":
                solutions, errors = self.server.solutions.get_solutions()
                directory = self.server.solutions.directory
                self._send_json({"solutions": [to_dict(s) for s in solutions], "errors": errors, "evaluation": get_evaluation(directory)})
            elif path.startswith("/api/solutions/"):
                self._send_solution(path.removeprefix("/api/solutions/").split("/"))
            else:
                self._send_error(HTTPStatus.NOT_FOUND, "Not found")
        except RenderError as error:
            self._send_error(HTTPStatus.INTERNAL_SERVER_ERROR, str(error))
        except (BrokenPipeError, ConnectionResetError):
            self.close_connection = True

    def _send_solution(self, parts: list[str]) -> None:
        solutions = self.server.solutions
        if len(parts) == 2 and parts[1] == "utilization":
            self._send_json(solutions.get_utilization(parts[0]))
            return

        file = solutions.get_path(parts[0], parts[2]) if len(parts) == 3 else None
        if file is None:
            self._send_error(HTTPStatus.NOT_FOUND, "No such solution or file")
        elif parts[1] == "graph" and parts[2] in GRAPHS:
            self._send_gzipped(self.server.graphs.render(file), "image/svg+xml; charset=utf-8")
        elif parts[1] == "file":
            self._send(file.read_bytes(), "text/plain; charset=utf-8")
        else:
            self._send_error(HTTPStatus.NOT_FOUND, "No such solution or file")

    def _send_json(self, content: object) -> None:
        self._send(json.dumps(content).encode(), "application/json")

    def _send_error(self, status: HTTPStatus, message: str) -> None:
        self._send(json.dumps({"error": message}).encode(), "application/json", status)

    def _send(self, body: bytes, content_type: str, status: HTTPStatus = HTTPStatus.OK) -> None:
        self._send_gzipped(gzip.compress(body, compresslevel=5), content_type, status)

    def _send_gzipped(self, body: bytes, content_type: str, status: HTTPStatus = HTTPStatus.OK) -> None:
        accepts_gzip = "gzip" in self.headers.get("Accept-Encoding", "")
        if not accepts_gzip:
            body = gzip.decompress(body)

        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Content-Type-Options", "nosniff")
        if accepts_gzip:
            self.send_header("Content-Encoding", "gzip")
        self.end_headers()
        self.wfile.write(body)

    def log_request(self, code: object = "-", size: object = "-") -> None:
        pass


def guess_network_address() -> str | None:
    """The address this machine uses to reach other networks. Connecting a UDP socket picks the
    route without sending anything."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.connect(("192.0.2.1", 9))  # reserved for documentation, so nobody's address
            return probe.getsockname()[0]
        except OSError:
            return None


def main() -> None:
    parser = argparse.ArgumentParser(description="Browse synthesized solutions in a web page.", formatter_class=argparse.ArgumentDefaultsHelpFormatter)
    parser.add_argument("--host", default=DEFAULT_HOST, help=f"address to listen on; {ALL_INTERFACES} lets other machines in the network connect")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="port to listen on")
    parser.add_argument("--dir", type=Path, default=PROJECT_DIR / "synthesized", help="directory with the solutions")
    args = parser.parse_args()

    if not args.dir.is_dir():
        sys.exit(f"No such directory: {args.dir}")

    try:
        server = SolutionsServer((args.host, args.port), args.dir.resolve())
    except (OSError, OverflowError) as error:
        sys.exit(f"Cannot listen on {args.host}:{args.port}: {error}")

    print(f"Serving {args.dir}")
    if args.host == ALL_INTERFACES:
        address = guess_network_address()
        print(f"  This machine:   http://localhost:{args.port}")
        print(f"  Other machines: http://{address}:{args.port}" if address else "  Other machines: could not guess this machine's address")
    else:
        print(f"  http://{args.host}:{args.port}")
    print("Press Ctrl+C to stop", flush=True)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
