#!/usr/bin/env python3
"""Output throughput of a recirculating program under fixed offered loads: the data behind the
paper's recirculation performance model figures (appendix "Tofino Performance Prediction").

Every packet is recirculated once; a fraction s0 of them a second time, and a fraction s1 of
those a third time. Two figures' worth of points, for each offered load T_in:
  - double recirculation: s0 from 0 to 1, s1 = 0;
  - triple recirculation: s0 in {0.25, 0.5, 0.75, 1}, s1 from 0 to 1.
Every input shares one output port (the first input's transmit side), as in the paper.

--inputs picks how many DUT input ports offer T_in. The TG copies each packet to every input at
once, so below line rate n inputs offer new packets in bursts of n times one port's rate; "auto"
uses as few as can carry T_in, ceil(T_in / 100G): every input then runs at line rate, or alone.

Plot with plots/plot_tput_recirc_model.py.
"""

import argparse
import math
import tomli

from pathlib import Path

from experiments.experiment import ExperimentTracker, DEFAULT_EXPERIMENT_ITERATIONS
from experiments.recirc_model import PORT_CAPACITY_GBPS, RecircModelFixedLoad, RecircModelTestbed, RecircPoint
from utils.kill_hosts import kill_hosts_on_sigint
from utils.constants import *

DEFAULT_TIN_GBPS = [10, 50, 75, 100, 200, 400, 800]
DEFAULT_PKT_SIZE = 256
TRIPLE_S0 = [0.25, 0.5, 0.75, 1.0]


def fractions(step: float) -> list[float]:
    n = round(1 / step)
    return [round(i / n, 2) for i in range(n + 1)]


def nb_inputs(tin: float, inputs: str) -> int:
    if inputs == "auto":
        return math.ceil(tin / PORT_CAPACITY_GBPS)
    return int(inputs)


def grid(tin_gbps: list[float], step: float, inputs: str) -> list[RecircPoint]:
    points: list[RecircPoint] = []
    for tin in tin_gbps:
        pairs = [(s0, 0.0) for s0 in fractions(step)] + [(s0, s1) for s0 in TRIPLE_S0 for s1 in fractions(step)]
        for s0, s1 in pairs:
            point = RecircPoint(tin_gbps=float(tin), s0=s0, s1=s1, inputs=nb_inputs(tin, inputs))
            if point not in points:
                points.append(point)
    return points


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-c", "--config-file", type=Path, default=EVAL_DIR / "experiment_config.toml", help="Path to config file")
    parser.add_argument("--tin", type=float, nargs="+", default=DEFAULT_TIN_GBPS, help="Offered loads (Gbps, wire rate)")
    parser.add_argument("--step", type=float, default=0.1, help="Step of s0 and s1 (a multiple of 0.05)")
    parser.add_argument("--inputs", default="auto", help='DUT input ports offering T_in: a number, or "auto"')
    parser.add_argument("--pkt-size", type=int, default=DEFAULT_PKT_SIZE, help="Frame size (bytes, CRC included)")
    parser.add_argument("--iterations", type=int, default=DEFAULT_EXPERIMENT_ITERATIONS)
    parser.add_argument("--out", type=Path, default=DATA_DIR / "tput_recirc_model.csv")
    args = parser.parse_args()

    with open(args.config_file, "rb") as f:
        config = tomli.load(f)

    kill_hosts_on_sigint(config)

    testbed = RecircModelTestbed(config)

    exp_tracker = ExperimentTracker()
    exp_tracker.add_experiment(
        RecircModelFixedLoad(
            name="Recirculation model",
            save_name=args.out,
            testbed=testbed,
            points=grid(args.tin, args.step, args.inputs),
            pkt_size=args.pkt_size,
            shared_output=True,
            iterations=args.iterations,
            experiment_log_file=config["logs"]["experiment"],
        )
    )
    exp_tracker.run_experiments()

    testbed.terminate()


if __name__ == "__main__":
    main()
