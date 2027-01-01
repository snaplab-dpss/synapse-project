"""What the testbed measured, and the expert solutions the synthesized ones are compared with."""

from statistics import mean
from typing import Optional

from paper.util.experts import DATA_DIR, EXPERT_NFS
from paper.util.solutions import SYNTHESIZED_DIR
from paper.util.tput_eval_data import parse_tput_eval_data_file
from solutions_viewer.solutions import NF_LABELS, NF_NAMES, get_resources

SYSTEM_FILES = {"Gallium": "tput_gallium_{}.csv", "Tessera": "tput_synapse_{}.csv"}

# Unlike the others, measured on a single pipe.
MEASUREMENT_NOTES = {"horuseye": "Measured on one of the switch's four pipes"}


def get_measurements() -> list[dict]:
    files = [
        (nf, system, DATA_DIR / name.format(nf))
        for nf in NF_LABELS
        for system, name in SYSTEM_FILES.items()
    ]
    files += [
        (expert_nf.nf, expert.name, expert.tput_file)
        for expert_nf in EXPERT_NFS
        for expert in expert_nf.experts
    ]
    return [
        {
            "nf": nf,
            "system": system,
            "churn_fpm": key.churn,
            "skew": key.skew,
            "pps": mean(values.pps),
            "min_pps": min(values.pps),
            "max_pps": max(values.pps),
            "runs": len(values.pps),
            "runs_pps": values.pps,
        }
        for nf, system, file in files
        if file.exists()
        for key, values in sorted(
            parse_tput_eval_data_file(file).items(), key=lambda item: (item[0].churn, item[0].skew)
        )
    ]


def get_experts() -> list[dict]:
    return [
        {
            "nf": expert_nf.nf,
            "nf_label": expert_nf.label,
            "nf_name": NF_NAMES[expert_nf.nf],
            "system": expert.name,
            **get_resources(expert.resources_file),
        }
        for expert_nf in EXPERT_NFS
        for expert in expert_nf.experts
    ]


def get_evaluation(directory) -> Optional[dict]:
    """Only the repository's own solutions were evaluated."""
    if directory != SYNTHESIZED_DIR:
        return None
    return {
        "measurements": get_measurements(),
        "experts": get_experts(),
        "notes": MEASUREMENT_NOTES,
    }
