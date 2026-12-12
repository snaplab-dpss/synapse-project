#!/usr/bin/env python3

# Controller for the NetBeacon expert baseline.
#
# Brings up the front-panel ports and installs the trained models, which upstream ships already
# encoded as table entries (entries.json, see convert_entries.py), then exits: both persist inside
# bf_switchd.
#
# With --learn it then stays and does the controller's runtime job, as upstream's controller.py
# does: the data plane sends a digest when a flow's class becomes final, and the controller
# installs that class in Flow_result for both directions of the flow, so the flow's later packets
# take the class from the table and its register slot can be given to another flow.

import argparse
import json
import os

import bfrt_grpc.client as gc

GRPC_SERVER_IP = "127.0.0.1"
GRPC_SERVER_PORT = 50052
P4_PROGRAM_NAME = "netbeacon"
DEFAULT_PORT_SPEED = 100

FRONT_PANEL_PORTS = [p for p in range(1, 33)]

ENTRIES_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "entries.json")

FLOW_RESULT_TABLE = "SwitchIngress.Flow_result"
FLOW_RESULT_ACTION = "SwitchIngress.Set_flow_result"
DIGEST = "digest_a"

# Upstream's policy for Flow_result: once this many flows are installed, the 10 oldest go.
MAX_DETERMINED_FLOWS = 1500
EVICTED_AT_ONCE = 10


class Ports:
    def __init__(self, bfrt_info):
        self.bfrt_info = bfrt_info
        self.port_table = self.bfrt_info.table_get("$PORT")
        self.port_hdl_info_table = self.bfrt_info.table_get("$PORT_HDL_INFO")
        self.port_stat = self.bfrt_info.table_get("$PORT_STAT")

        self.dev_to_front_panel = {}
        self.front_panel_to_dev_port = {}

    def get_dev_port(self, front_panel_port, lane=0):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        key = self.port_hdl_info_table.make_key([gc.KeyTuple("$CONN_ID", front_panel_port), gc.KeyTuple("$CHNL_ID", lane)])
        resp = self.port_hdl_info_table.entry_get(target, [key], {"from_hw": False})

        dev_port = next(resp)[0].to_dict()["$DEV_PORT"]
        self.dev_to_front_panel[dev_port] = front_panel_port
        self.front_panel_to_dev_port[front_panel_port] = dev_port

        return dev_port

    def get_dev_ports(self, front_panel_ports):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        resp = self.port_hdl_info_table.entry_get(
            target,
            [
                self.port_hdl_info_table.make_key(
                    [
                        gc.KeyTuple("$CONN_ID", front_panel_port),
                        gc.KeyTuple("$CHNL_ID", 0),
                    ]
                )
                for front_panel_port in front_panel_ports
            ],
            {"from_hw": False},
        )

        for entry in resp:
            data = entry[0].to_dict()
            key = entry[1].to_dict()

            dev_port = data["$DEV_PORT"]
            front_panel_port = key["$CONN_ID"]["value"]

            self.dev_to_front_panel[dev_port] = front_panel_port
            self.front_panel_to_dev_port[front_panel_port] = dev_port

        return self.front_panel_to_dev_port

    def get_front_panel_port(self, dev_port):
        if dev_port in self.dev_to_front_panel:
            return self.dev_to_front_panel[dev_port]

        self.get_dev_ports(FRONT_PANEL_PORTS)
        print("I want", dev_port)
        print(self.dev_to_front_panel)
        return self.dev_to_front_panel[dev_port]

    # Port list is a list of tuples: (front panel port, lane, speed, FEC string).
    # Speed is one of {10, 25, 40, 50, 100}.
    # FEC string is one of {"none", "fc", "rs"}.
    # Look in $SDE_INSTALL/share/bf_rt_shared/*.json for more info.
    def add_ports(self, port_list):
        speed_conversion_table = {
            10: "BF_SPEED_10G",
            25: "BF_SPEED_25G",
            40: "BF_SPEED_40G",
            50: "BF_SPEED_50G",
            100: "BF_SPEED_100G",
        }

        fec_conversion_table = {
            "none": "BF_FEC_TYP_NONE",
            "fec": "BF_FEC_TYP_FC",
            "rs": "BF_FEC_TYP_RS",
        }

        speed_to_fec = {
            10: "none",
            25: "none",
            40: "none",
            50: "none",
            100: "rs",
        }

        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        for front_panel_port, speed in port_list:
            fec = speed_to_fec[speed]
            key = self.port_table.make_key([gc.KeyTuple("$DEV_PORT", self.get_dev_port(front_panel_port))])
            data = self.port_table.make_data(
                [
                    gc.DataTuple("$SPEED", str_val=speed_conversion_table[speed]),
                    gc.DataTuple("$FEC", str_val=fec_conversion_table[fec]),
                    gc.DataTuple("$PORT_ENABLE", bool_val=True),
                ]
            )

            self.port_table.entry_add(target, [key], [data])

    def add_port(self, front_panel_port, speed):
        self.add_ports([(front_panel_port, speed)])


def key_tuples(key, priority):
    tuples = []
    for field, match in key.items():
        if isinstance(match, list):
            tuples.append(gc.KeyTuple(field, match[0], match[1]))
        else:
            tuples.append(gc.KeyTuple(field, match))
    if priority is not None:
        tuples.append(gc.KeyTuple("$MATCH_PRIORITY", priority))
    return tuples


def install_entries(bfrt_info, entries):
    target = gc.Target(device_id=0, pipe_id=0xFFFF)

    per_table = {}
    for entry in entries:
        per_table.setdefault(entry["table"], []).append(entry)

    for table_name, table_entries in per_table.items():
        table = bfrt_info.table_get(table_name)
        keys = [table.make_key(key_tuples(e["key"], e["priority"])) for e in table_entries]
        data = [table.make_data([gc.DataTuple(name, value) for name, value in e["data"].items()], e["action"]) for e in table_entries]
        table.entry_add(target, keys, data)
        print("{}: {} entries".format(table_name, len(table_entries)))


def flow_result_keys(table, flow):
    forward = [
        gc.KeyTuple("hdr.ipv4.src_addr", flow["src_addr"]),
        gc.KeyTuple("hdr.ipv4.dst_addr", flow["dst_addr"]),
        gc.KeyTuple("ig_md.src_port", flow["src_port"]),
        gc.KeyTuple("ig_md.dst_port", flow["dst_port"]),
        gc.KeyTuple("hdr.ipv4.protocol", flow["protocol"]),
    ]
    backward = [
        gc.KeyTuple("hdr.ipv4.src_addr", flow["dst_addr"]),
        gc.KeyTuple("hdr.ipv4.dst_addr", flow["src_addr"]),
        gc.KeyTuple("ig_md.src_port", flow["dst_port"]),
        gc.KeyTuple("ig_md.dst_port", flow["src_port"]),
        gc.KeyTuple("hdr.ipv4.protocol", flow["protocol"]),
    ]
    return [table.make_key(forward), table.make_key(backward)]


def flow_id(flow):
    return (flow["src_addr"], flow["dst_addr"], flow["src_port"], flow["dst_port"], flow["protocol"])


def reversed_flow_id(flow):
    return (flow["dst_addr"], flow["src_addr"], flow["dst_port"], flow["src_port"], flow["protocol"])


def learn(grpc_client, bfrt_info):
    target = gc.Target(device_id=0, pipe_id=0xFFFF)
    table = bfrt_info.table_get(FLOW_RESULT_TABLE)
    learn_filter = bfrt_info.learn_get(DIGEST)

    determined = {}  # Insertion-ordered: the oldest flows first.

    print("Learning determined flows", flush=True)
    while True:
        try:
            digest = grpc_client.digest_get()
        except RuntimeError as e:
            if "Digest list not received" in str(e):
                continue
            raise

        for item in learn_filter.make_data_list(digest):
            flow = item.to_dict()
            if flow_id(flow) in determined or reversed_flow_id(flow) in determined:
                continue

            if len(determined) >= MAX_DETERMINED_FLOWS:
                keys = []
                for oldest in list(determined)[:EVICTED_AT_ONCE]:
                    keys += flow_result_keys(table, determined.pop(oldest))
                table.entry_del(target, keys)

            keys = flow_result_keys(table, flow)
            data = [table.make_data([gc.DataTuple("result", flow["result"])], FLOW_RESULT_ACTION)] * 2
            table.entry_add(target, keys, data)
            determined[flow_id(flow)] = flow
            print("Determined flow {} -> class {}".format(flow_id(flow), flow["result"]), flush=True)


def main():
    parser = argparse.ArgumentParser(description="NetBeacon controller")
    parser.add_argument("--learn", action="store_true", help="skip the setup and install determined flows from digests until killed")
    args = parser.parse_args()

    grpc_client = gc.ClientInterface("{}:{}".format(GRPC_SERVER_IP, GRPC_SERVER_PORT), 0, 0)
    grpc_client.bind_pipeline_config(P4_PROGRAM_NAME)
    bfrt_info = grpc_client.bfrt_info_get(P4_PROGRAM_NAME)

    if args.learn:
        learn(grpc_client, bfrt_info)
        return

    ports = Ports(bfrt_info)
    for port in FRONT_PANEL_PORTS:
        ports.add_port(port, DEFAULT_PORT_SPEED)
    print("Configured ports: {}".format(FRONT_PANEL_PORTS))

    with open(ENTRIES_FILE) as f:
        install_entries(bfrt_info, json.load(f))


if __name__ == "__main__":
    main()
