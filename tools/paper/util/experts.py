"""The NFs that have expert-crafted solutions, and where their measurements and resource reports live."""

from dataclasses import dataclass
from pathlib import Path

PROJECT_DIR = Path(__file__).resolve().parents[3]
DATA_DIR = PROJECT_DIR / "eval" / "data"
TOFINO_DIR = PROJECT_DIR / "tofino"


@dataclass(frozen=True)
class Expert:
    name: str
    tput_file: Path
    resources_file: Path


@dataclass(frozen=True)
class ExpertNF:
    label: str
    nf: str
    experts: list[Expert]


EXPERT_NFS = [
    ExpertNF(
        "KVS",
        "kvs",
        [
            Expert("NetCache", DATA_DIR / "tput_netcache.csv", TOFINO_DIR / "experts" / "netcache" / "p4" / "netcache-resources.txt"),
            Expert("Switcharoo", DATA_DIR / "tput_switcharoo.csv", TOFINO_DIR / "experts" / "switcharoo" / "p4" / "switcharoo-resources.txt"),
        ],
    ),
    ExpertNF("HLL", "hyperloglog", [Expert("HyperLogLog", DATA_DIR / "tput_hyperloglog.csv", TOFINO_DIR / "experts" / "hyperloglog" / "p4" / "hyperloglog-resources.txt")]),
    ExpertNF("SC", "smartcookie", [Expert("SmartCookie", DATA_DIR / "tput_smartcookie.csv", TOFINO_DIR / "experts" / "smartcookie" / "p4" / "smartcookie-resources.txt")]),
    ExpertNF("M4", "meta4", [Expert("Meta4", DATA_DIR / "tput_meta4.csv", TOFINO_DIR / "experts" / "meta4" / "p4" / "meta4-resources.txt")]),
    ExpertNF("NB", "netbeacon", [Expert("NetBeacon", DATA_DIR / "tput_netbeacon.csv", TOFINO_DIR / "experts" / "netbeacon" / "p4" / "netbeacon-resources.txt")]),
    ExpertNF("HE", "horuseye", [Expert("HorusEye", DATA_DIR / "tput_horuseye.csv", TOFINO_DIR / "experts" / "horuseye" / "p4" / "horuseye-resources.txt")]),
]
