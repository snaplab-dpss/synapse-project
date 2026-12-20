#!/usr/bin/env python3

import argparse
import json
import posixpath
import socket
import sys
import threading
from functools import partial
from http import HTTPStatus
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlsplit

from solutions_viewer.index import INDEX_FILE, STATIC_DIR, write_index
from solutions_viewer.solutions import SolutionsDirectory

CURRENT_DIR = Path(__file__).resolve().parent
PROJECT_DIR = CURRENT_DIR.parent
SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"
PAGE = f"/{STATIC_DIR.relative_to(PROJECT_DIR).as_posix()}/"
INDEX = f"/{INDEX_FILE.relative_to(PROJECT_DIR).as_posix()}"
SERVED = (PAGE, f"/{SYNTHESIZED_DIR.relative_to(PROJECT_DIR).as_posix()}/")

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 8000
ALL_INTERFACES = "0.0.0.0"


class Index:
    """Written again for each request, so that the page always shows the solutions as they are now: only the
    solutions whose files changed are read again."""

    def __init__(self) -> None:
        self.solutions = SolutionsDirectory(SYNTHESIZED_DIR)
        self.lock = threading.Lock()

    def update(self) -> int:
        with self.lock:
            return write_index(self.solutions)


class RequestHandler(SimpleHTTPRequestHandler):
    """The page's files and the solutions' files, as a static host would serve them, and nothing else of the
    repository."""

    index: Index

    extensions_map = {**SimpleHTTPRequestHandler.extensions_map, ".dot": "text/plain", ".p4": "text/plain", ".cpp": "text/plain"}

    def send_head(self):
        path = posixpath.normpath(unquote(urlsplit(self.path).path))
        if path == "/":
            self.send_response(HTTPStatus.FOUND)
            self.send_header("Location", PAGE)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return None
        if not any(f"{path}/".startswith(prefix) for prefix in SERVED):
            self.send_error(HTTPStatus.NOT_FOUND)
            return None
        if path == INDEX:
            try:
                self.index.update()
            except (AssertionError, KeyError, OSError, ValueError) as error:
                self.send_json_error(f"Could not index the solutions: {type(error).__name__}: {error}")
                return None
        return super().send_head()

    def send_json_error(self, message: str) -> None:
        body = json.dumps({"error": message}).encode()
        self.send_response(HTTPStatus.INTERNAL_SERVER_ERROR)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def end_headers(self) -> None:
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()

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
    parser = argparse.ArgumentParser(description="Browse the synthesized solutions in a web page.", formatter_class=argparse.ArgumentDefaultsHelpFormatter)
    parser.add_argument("--host", default=DEFAULT_HOST, help=f"address to listen on; {ALL_INTERFACES} lets other machines in the network connect")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="port to listen on")
    args = parser.parse_args()

    RequestHandler.index = Index()
    print(f"Indexed {RequestHandler.index.update()} solutions")

    try:
        server = ThreadingHTTPServer((args.host, args.port), partial(RequestHandler, directory=str(PROJECT_DIR)))
    except (OSError, OverflowError) as error:
        sys.exit(f"Cannot listen on {args.host}:{args.port}: {error}")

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
