import sys
from typing import NoReturn

import rich


def print_warning(message: str) -> None:
    rich.print(f"[bold bright_yellow]WARNING:[/bold bright_yellow] {message}")


def exit_with_error(message: str) -> NoReturn:
    rich.print(f"[bold red]ERROR:[/bold red] {message}", file=sys.stderr)
    sys.exit(1)
