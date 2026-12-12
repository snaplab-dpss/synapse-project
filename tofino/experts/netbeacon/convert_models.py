#!/usr/bin/env python3

# Turns the trained models upstream ships (model_generation/models: scikit-learn trees exported as
# .dot, one XGBoost tree dumped as text) into the decision tree files the DPDK NF loads: one step
# per line, "split <leaf> <feature> <threshold>" or "value <leaf> <value>", where the two leaves a
# split creates take the next two unused node numbers. Run once; the result is committed.
#
#   python3 -I convert_models.py <upstream>/model_generation/models ../../../dpdk-nfs/netbeacon/models
#
# Features are integers, so upstream's thresholds become integer ones: "f <= 303.5" is f <= 303 and
# "f < 39" is f <= 38. Leaf values are those upstream's table generators produce (tree_to_table):
# the most likely class, counted from 1, and for the flow-size model the probability of a long flow
# in percent. The class at the last inference point is final, which upstream's controller marks by
# adding 50 when it loads the tables.

import math
import re
import sys

from collections import deque
from pathlib import Path

# The position of a feature in these lists is its number in the tree files, and the order in which
# the NF fills its feature arrays.
PACKET_FEATURES = ["proto", "total_len", "diffserv", "ttl", "tcp_dataOffset", "tcp_window", "udp_length"]
FLOW_FEATURES = ["bin_3", "bin_5", "pkt_size_avg", "pkt_size_max", "pkt_size_min", "flow_iat_min", "pkt_size_var_approx"]

INFERENCE_POINTS = [2, 4, 8, 32, 256, 512, 2048]
FINAL = 50


def parse_random_forest_tree(path: Path, final: bool) -> tuple[dict, dict]:
    nodes, children = {}, {}
    for line in open(path):
        if m := re.match(r'(\d+) \[label="(\w+) <= ([-\d.e+]+)\\n', line):
            nodes[int(m[1])] = (m[2], math.floor(float(m[3])))
        elif m := re.match(r'(\d+) \[label=".*value = \[(.*?)\]', line):
            votes = [float(v) for v in m[2].split(",")]
            nodes[int(m[1])] = votes.index(max(votes)) + 1 + (FINAL if final else 0)
        elif m := re.match(r"(\d+) -> (\d+)", line):
            children.setdefault(int(m[1]), []).append(int(m[2]))
    return nodes, children


def parse_xgboost_tree(path: Path) -> tuple[dict, dict]:
    nodes, children = {}, {}
    for line in open(path):
        if m := re.match(r"\s*(\d+):\[(\w+)<([-\d.e+]+)\] yes=(\d+),no=(\d+)", line):
            nodes[int(m[1])] = (m[2], math.ceil(float(m[3])) - 1)
            children[int(m[1])] = [int(m[4]), int(m[5])]
        elif m := re.match(r"\s*(\d+):leaf=([-\d.e+]+)", line):
            nodes[int(m[1])] = round(100 / (1 + math.exp(-float(m[2]))))
    return nodes, children


def write_tree(nodes: dict, children: dict, features: list[str], path: Path) -> None:
    lines = []
    next_node = 1
    pending = deque([(0, 0)])  # (node in upstream's file, leaf in ours)
    while pending:
        upstream, leaf = pending.popleft()
        if isinstance(nodes[upstream], tuple):
            feature, threshold = nodes[upstream]
            assert threshold >= 0
            lines.append(f"split {leaf} {features.index(feature)} {threshold}")
            left, right = children[upstream]
            pending += [(left, next_node), (right, next_node + 1)]
            next_node += 2
        else:
            lines.append(f"value {leaf} {nodes[upstream]}")
    assert next_node == len(nodes)
    path.write_text("\n".join(lines) + "\n")
    print(f"{next_node:5} nodes  {path.name}")


def main():
    if len(sys.argv) != 3:
        sys.exit(f"usage: {sys.argv[0]} <upstream models dir> <output dir>")
    upstream, out = Path(sys.argv[1]), Path(sys.argv[2])

    write_tree(*parse_xgboost_tree(upstream / "flow_size_predict_1xgb.txt"), PACKET_FEATURES, out / "flow-size.tree")
    write_tree(*parse_random_forest_tree(upstream / "class_pkt_1rf_0.dot", final=False), PACKET_FEATURES, out / "packet.tree")
    for point in INFERENCE_POINTS:
        tree = parse_random_forest_tree(upstream / f"class_flow_phase_{point}pkt_1rf_0.dot", final=point == INFERENCE_POINTS[-1])
        write_tree(*tree, FLOW_FEATURES, out / f"flow-{point}.tree")


if __name__ == "__main__":
    main()
