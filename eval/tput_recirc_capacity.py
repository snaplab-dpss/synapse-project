#!/usr/bin/env python3
"""Capacity of one pipe's recirculation port (C_R in the recirculation performance model).

Two 100G input ports each recirculate everything once and leave back through their own port, so
the recirculation port is offered 200G and nothing else on the path can be the bottleneck: what
comes out is what the recirculation port carries.

The model takes C_R from here; plots/plot_tput_recirc_model.py reads this file.
"""

import argparse
import tomli

from pathlib import Path

from experiments.experiment import ExperimentTracker, DEFAULT_EXPERIMENT_ITERATIONS
from experiments.recirc_model import RecircModelFixedLoad, RecircModelTestbed, RecircPoint
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

OFFERED_GBPS = 200
INPUTS = 2
DEFAULT_PKT_SIZES = [256]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")
    parser.add_argument("--pkt-sizes", type=int, nargs="+", default=DEFAULT_PKT_SIZES, help="Frame sizes (bytes, CRC included)")
    parser.add_argument("--iterations", type=int, default=DEFAULT_EXPERIMENT_ITERATIONS)
    parser.add_argument("--out", type=Path, default=DATA_DIR / "tput_recirc_capacity.csv")
    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    testbed = RecircModelTestbed(config)

    exp_tracker = ExperimentTracker()
    for pkt_size in args.pkt_sizes:
        exp_tracker.add_experiment(
            RecircModelFixedLoad(
                name=f"Recirculation capacity ({pkt_size}B)",
                save_name=args.out,
                testbed=testbed,
                points=[RecircPoint(tin_gbps=float(OFFERED_GBPS), s0=0.0, s1=0.0, inputs=INPUTS)],
                pkt_size=pkt_size,
                shared_output=False,
                iterations=args.iterations,
                experiment_log_file=config["logs"]["experiment"],
            )
        )
    exp_tracker.run_experiments()

    testbed.terminate()


if __name__ == "__main__":
    main()
