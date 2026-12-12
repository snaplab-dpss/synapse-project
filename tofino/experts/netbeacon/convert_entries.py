#!/usr/bin/env python3

# Turns the two pickles upstream ships (switch/control_plane/*.pkl: the trained models already
# encoded as table entries) into entries.json, the form netbeacon.py installs. Run once; the
# result is committed, so nothing unpickles at experiment time.
#
#   python3 -I convert_entries.py <upstream>/switch/control_plane entries.json
#
# The table, key, action and data names, and the arithmetic on the class probabilities, are those
# of upstream's controller.py (load_tb_*).

import json
import pickle
import sys

from pathlib import Path

# The pickles hold lists, ints and numpy arrays; nothing else is allowed to load.
ALLOWED_GLOBALS = {
    ("numpy.core.multiarray", "_reconstruct"),
    ("numpy.core.multiarray", "scalar"),
    ("numpy", "ndarray"),
    ("numpy", "dtype"),
    ("_codecs", "encode"),
}


class RestrictedUnpickler(pickle.Unpickler):
    def find_class(self, module, name):
        if (module, name) not in ALLOWED_GLOBALS:
            raise pickle.UnpicklingError(f"refusing to load {module}.{name}")
        return super().find_class(module, name)


def load(path: Path):
    with open(path, "rb") as f:
        return RestrictedUnpickler(f, encoding="latin1").load()


def ternary(value, mask) -> list[int]:
    return [int(value), int(mask)]


def bin_entries(bin_table) -> list[dict]:
    entries = []
    for i, (value, mask) in enumerate(bin_table[::-1], start=1):
        for table, hit, miss in [
            (f"SwitchIngress.pkt_bin{i}", f"SwitchIngress.Update_bin{i}", f"SwitchIngress.Read_bin{i}"),
            (f"SwitchIngress.Init_bin{i}_table", f"SwitchIngress.Init1_bin{i}", f"SwitchIngress.Init0_bin{i}"),
        ]:
            entries.append({"table": table, "priority": 1, "key": {"hdr.ipv4.total_len": ternary(value, mask)}, "action": hit, "data": {}})
            entries.append({"table": table, "priority": 2, "key": {"hdr.ipv4.total_len": ternary(0, 0)}, "action": miss, "data": {}})
    return entries


def feature_entries(rows, n: int, field: str, with_total_pkts: bool) -> list[dict]:
    entries = []
    for row in rows:
        key = {field: ternary(row[1], row[2])}
        if with_total_pkts:
            key["ig_md.total_pkts"] = int(row[4])
        entries.append(
            {
                "table": f"SwitchIngress.Feat{n}",
                "priority": int(row[0]),
                "key": key,
                "action": f"SwitchIngress.feat{n}_hit",
                "data": {"ind": int(row[3])},
            }
        )
    return entries


# The (value, mask) pair of each feature's range marks sits at these columns of a tree row.
PKT_TREE_COLUMNS = {
    "ig_md.feat3_encode": 10,
    "ig_md.feat4_encode": 8,
    "ig_md.feat5_encode": 2,
    "ig_md.feat6_encode": 12,
    "ig_md.feat7_encode": 6,
    "ig_md.feat8_encode": 0,
    "ig_md.feat9_encode": 4,
}

FLOW_TREE_COLUMNS = {
    "ig_md.feat10_encode": 7,
    "ig_md.feat11_encode": 5,
    "ig_md.feat12_encode": 11,
    "ig_md.feat13_encode": 1,
    "ig_md.feat14_encode": 13,
    "ig_md.feat15_encode": 3,
    "ig_md.feat16_encode": 9,
}


def tree_key(row, columns: dict) -> dict:
    return {field: ternary(row[c], row[c + 1]) for field, c in columns.items()}


def confidence(probabilities) -> int:
    return int(round(max(probabilities) * 100))


def predicted_class(probabilities) -> int:
    return int(probabilities.argmax()) + 1


def flow_size_tree_entries(rows) -> list[dict]:
    return [
        {
            "table": "SwitchIngress.Flow_Size_Tree",
            "priority": None,
            "key": tree_key(row, PKT_TREE_COLUMNS),
            "action": "SwitchIngress.SetFlowSize",
            "data": {"result": int(row[14])},
        }
        for row in rows
    ]


def pkt_tree_entries(rows) -> list[dict]:
    return [
        {
            "table": "SwitchIngress.Pkt_Tree",
            "priority": None,
            "key": tree_key(row, PKT_TREE_COLUMNS),
            "action": "SwitchIngress.SetClass_Pkt_Tree",
            "data": {"confidence": confidence(row[14]), "result": predicted_class(row[14])},
        }
        for row in rows
    ]


# A class above this is final: the flow is "determined" and leaves the per-flow path.
DETERMINED = 50
LAST_INFERENCE_POINT = 2048


def flow_tree_entries(rows) -> list[dict]:
    entries = []
    for row in rows:
        result = predicted_class(row[15])
        if row[0] == LAST_INFERENCE_POINT:
            result += DETERMINED
        key = tree_key(row, FLOW_TREE_COLUMNS)
        key["ig_md.total_pkts"] = int(row[0])
        entries.append(
            {
                "table": "SwitchIngress.Flow_Tree",
                "priority": None,
                "key": key,
                "action": "SwitchIngress.SetClass_Flow_Tree",
                "data": {"confidence": confidence(row[15]), "result": result},
            }
        )
    return entries


def main():
    if len(sys.argv) != 3:
        sys.exit(f"usage: {sys.argv[0]} <upstream control_plane dir> <entries.json>")

    upstream = Path(sys.argv[1])
    bin_table, flow_features, flow_tree = load(upstream / "bin_table_and_class_flow.pkl")
    pkt_features, flow_size_tree, pkt_tree = load(upstream / "flow_size_and_class_pkt.pkl")

    entries = bin_entries(bin_table)

    for n, feature, field in [
        (3, "tcp_window", "ig_md.tcp_window"),
        (4, "tcp_dataOffset", "ig_md.tcp_data_offset"),
        (5, "total_len", "hdr.ipv4.total_len"),
        (6, "udp_length", "ig_md.udp_length"),
        (7, "ttl", "hdr.ipv4.ttl"),
        (8, "proto", "hdr.ipv4.protocol"),
        (9, "diffserv", "hdr.ipv4.diffserv"),
    ]:
        entries += feature_entries(pkt_features[feature], n, field, with_total_pkts=False)

    for n, feature, field in [
        (10, "bin_3", "ig_md.bin1"),
        (11, "bin_5", "ig_md.bin2"),
        (12, "pkt_size_avg", "ig_md.pkt_size_avg"),
        (13, "pkt_size_max", "ig_md.max_pkt_length"),
        (14, "pkt_size_min", "ig_md.min_pkt_length"),
        (15, "flow_iat_min", "ig_md.min_ipd"),
        (16, "pkt_size_var_approx", "ig_md.pkt_length_power_sum"),
    ]:
        entries += feature_entries(flow_features[feature], n, field, with_total_pkts=True)

    entries += flow_size_tree_entries(flow_size_tree)
    entries += pkt_tree_entries(pkt_tree)
    entries += flow_tree_entries(flow_tree)

    with open(sys.argv[2], "w") as f:
        f.write("[\n" + ",\n".join(json.dumps(e) for e in entries) + "\n]\n")

    per_table = {}
    for e in entries:
        per_table[e["table"]] = per_table.get(e["table"], 0) + 1
    for table, count in per_table.items():
        print(f"{count:6} {table}")
    print(f"{len(entries):6} total")


if __name__ == "__main__":
    main()
