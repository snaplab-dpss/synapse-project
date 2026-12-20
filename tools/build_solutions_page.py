#!/usr/bin/env python3
"""Writes what the solutions web page shows: an index of the solutions in synthesized, what their reports say, and the
evaluation's data. Run it whenever they change, and commit the index with them."""

import argparse
from pathlib import Path

from solutions_viewer.index import INDEX_FILE, write_index
from solutions_viewer.solutions import SolutionsDirectory

PROJECT_DIR = Path(__file__).resolve().parent.parent
SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"


def main() -> None:
    argparse.ArgumentParser(description=__doc__).parse_args()
    count = write_index(SolutionsDirectory(SYNTHESIZED_DIR))
    print(f"Wrote {INDEX_FILE.relative_to(PROJECT_DIR)}: {count} solutions")


if __name__ == "__main__":
    main()
