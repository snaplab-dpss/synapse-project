"""Where Tessera's synthesized solutions are, and how each one is named."""

from pathlib import Path

PROJECT_DIR = Path(__file__).resolve().parents[3]
SYNTHESIZED_DIR = PROJECT_DIR / "synthesized"

TOTAL_FLOWS = 40_000


def build_synapse_nf_name(nf: str, total_flows: int, churn: int, zipf: float) -> str:
    dist = f"{'unif' if zipf == 0.0 else 'zipf'}{str(int(zipf) if int(zipf) == zipf else zipf).replace('.', '_') if zipf != 0.0 else ''}"
    heuristic = "max-tput"
    return f"{nf}-f{total_flows}-c{churn}-{dist}-h{heuristic}"
