"""The index the web page reads: every solution, what its report says, where its files are, and the evaluation."""

import json
import os
from dataclasses import asdict
from pathlib import Path

from solutions_viewer.evaluation import get_evaluation
from solutions_viewer.solutions import FILES, SolutionsDirectory

STATIC_DIR = Path(__file__).resolve().parent / "static"
INDEX_FILE = STATIC_DIR / "solutions.json"


def build_index(directory: SolutionsDirectory) -> dict:
    solutions, errors = directory.get_solutions()
    return {
        "directory": Path(os.path.relpath(directory.directory, STATIC_DIR)).as_posix(),
        "suffixes": FILES,
        "solutions": [asdict(solution) for solution in solutions],
        "errors": errors,
        "evaluation": get_evaluation(directory.directory),
    }


def dump(value: object) -> str:
    """JSON with each record of a list of records on a line, so that a change shows as the lines of what it changed."""
    if isinstance(value, dict):
        return "{" + ",".join(f"{json.dumps(key)}:{dump(item)}" for key, item in value.items()) + "}"
    if isinstance(value, list) and value and all(isinstance(item, dict) for item in value):
        return "[\n" + ",\n".join(json.dumps(item, separators=(",", ":")) for item in value) + "\n]"
    return json.dumps(value, separators=(",", ":"))


def write_index(directory: SolutionsDirectory) -> int:
    """Writes the index if it changed. Returns the number of solutions."""
    index = build_index(directory)
    text = dump(index) + "\n"
    if not INDEX_FILE.is_file() or INDEX_FILE.read_text() != text:
        INDEX_FILE.write_text(text)
    return len(index["solutions"])
