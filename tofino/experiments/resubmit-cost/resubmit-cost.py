#!/usr/bin/env python3
"""Controller for resubmit-cost.p4.

  ports FP...                       print front-panel:dev-port:pipe for each front-panel port
  setup [--enable FP...] [--route IN OUT ...]
                                    bring the --enable ports up, and send each input to its output
  mode MODE                         forward: packets leave on their first pass. broadcast: they are
                                    copied to the ports set with `broadcast`. mirror: they leave and are also
                                    mirrored. resubmit-mirror: resubmitted once, then mirrored.
                                    resubmit: after one
                                    resubmit, without resubmit data. resubmit-data: with resubmit
                                    data. (Restarts the pass counters.)
  broadcast --copies N PORT...      the ports a packet is copied to in broadcast mode, N copies each
  mirror-to PORT                    the port the mirror modes send their copies to (egress drops them)
  mirrored                          print mirrored:packets, the copies that reached that port's egress
  passes                            print pass:packets for the first (1) and the second (2) pass
"""

from __future__ import annotations

import argparse

import bfrt_grpc.client as gc

GRPC_SERVER = "127.0.0.1:50052"
P4_PROGRAM_NAME = "resubmit-cost"

PORT_SPEED = "BF_SPEED_100G"
PORT_FEC = "BF_FEC_TYP_RS"

ALL_PIPES = gc.Target(device_id=0, pipe_id=0xFFFF)

# resubmit_flag of a packet on its first and on its second pass.
RESUBMIT_FLAGS = (0, 1)

MIRROR_SESSION = 1
# The mirrored copies are whole packets.
MIRROR_MAX_PKT_LEN = 16384

FIRST_PASS_ACTION_PER_MODE = {
    "forward": "Ingress.forward",
    "broadcast": "Ingress.broadcast",
    "mirror": "Ingress.forward_and_mirror",
    "resubmit-mirror": "Ingress.resubmit",
    "resubmit": "Ingress.resubmit",
    "resubmit-data": "Ingress.resubmit_with_data",
}


def pipe_of(dev_port):
    return dev_port >> 7


class Ports:
    def __init__(self, bfrt_info):
        self.port_table = bfrt_info.table_get("$PORT")
        self.port_hdl_info_table = bfrt_info.table_get("$PORT_HDL_INFO")

    def dev_port(self, front_panel_port: int) -> int:
        key = self.port_hdl_info_table.make_key([gc.KeyTuple("$CONN_ID", front_panel_port), gc.KeyTuple("$CHNL_ID", 0)])
        resp = self.port_hdl_info_table.entry_get(ALL_PIPES, [key], {"from_hw": False})
        return next(resp)[0].to_dict()["$DEV_PORT"]

    def enable(self, front_panel_ports: list[int]) -> None:
        for front_panel_port in front_panel_ports:
            key = self.port_table.make_key([gc.KeyTuple("$DEV_PORT", self.dev_port(front_panel_port))])
            data = self.port_table.make_data(
                [
                    gc.DataTuple("$SPEED", str_val=PORT_SPEED),
                    gc.DataTuple("$FEC", str_val=PORT_FEC),
                    gc.DataTuple("$PORT_ENABLE", bool_val=True),
                ]
            )
            try:
                self.port_table.entry_add(ALL_PIPES, [key], [data])
            except gc.BfruntimeReadWriteRpcException:
                self.port_table.entry_mod(ALL_PIPES, [key], [data])


def write_entry(table, key, data) -> None:
    try:
        table.entry_add(ALL_PIPES, [key], [data])
    except gc.BfruntimeReadWriteRpcException:
        table.entry_mod(ALL_PIPES, [key], [data])


def run_ports(ports: Ports, front_panel_ports: list[int]) -> None:
    for front_panel_port in front_panel_ports:
        dev_port = ports.dev_port(front_panel_port)
        print(f"{front_panel_port}:{dev_port}:{pipe_of(dev_port)}")


def run_setup(bfrt_info, ports: Ports, enable: list[int], routes: list[tuple[int, int]]) -> None:
    if enable:
        ports.enable(sorted(set(enable)))
        print(f"Enabled ports {sorted(set(enable))}")

    ports_tbl = bfrt_info.table_get("Ingress.ports_tbl")
    ports_tbl.entry_del(ALL_PIPES, [])
    for in_port, out_port in routes:
        key = ports_tbl.make_key([gc.KeyTuple("ig_intr_md.ingress_port", ports.dev_port(in_port))])
        data = ports_tbl.make_data([gc.DataTuple("out_port", ports.dev_port(out_port))], "Ingress.set_out_port")
        ports_tbl.entry_add(ALL_PIPES, [key], [data])
        print(f"Route {in_port} -> {out_port}")


BROADCAST_GROUP = 1


def run_broadcast(bfrt_info, ports: Ports, front_panel_ports: list[int], copies: int) -> None:
    node_table = bfrt_info.table_get("$pre.node")
    mgid_table = bfrt_info.table_get("$pre.mgid")
    dev_ports = [ports.dev_port(p) for p in front_panel_ports]

    mgid_key = mgid_table.make_key([gc.KeyTuple("$MGID", BROADCAST_GROUP)])
    try:
        mgid_table.entry_del(ALL_PIPES, [mgid_key])
    except gc.BfruntimeReadWriteRpcException:
        pass
    for _, key in node_table.entry_get(ALL_PIPES, [], {"from_hw": False}):
        if key:
            node_table.entry_del(ALL_PIPES, [key])

    # A node holds a port once: each further copy per port is one more node.
    node_ids = list(range(1, copies + 1))
    for node_id in node_ids:
        node_table.entry_add(
            ALL_PIPES,
            [node_table.make_key([gc.KeyTuple("$MULTICAST_NODE_ID", node_id)])],
            [
                node_table.make_data(
                    [
                        gc.DataTuple("$MULTICAST_RID", node_id),
                        gc.DataTuple("$MULTICAST_LAG_ID", int_arr_val=[]),
                        gc.DataTuple("$DEV_PORT", int_arr_val=dev_ports),
                    ]
                )
            ],
        )
    mgid_table.entry_add(
        ALL_PIPES,
        [mgid_key],
        [
            mgid_table.make_data(
                [
                    gc.DataTuple("$MULTICAST_NODE_ID", int_arr_val=node_ids),
                    gc.DataTuple("$MULTICAST_NODE_L1_XID_VALID", bool_arr_val=[False] * copies),
                    gc.DataTuple("$MULTICAST_NODE_L1_XID", int_arr_val=[0] * copies),
                ]
            )
        ],
    )
    print(f"Broadcast to ports {front_panel_ports}, {copies} cop{'y' if copies == 1 else 'ies'} each")


def run_mode(bfrt_info, mode: str) -> None:
    passes_tbl = bfrt_info.table_get("Ingress.passes_tbl")
    first_pass_action = FIRST_PASS_ACTION_PER_MODE[mode]
    second_pass_action = "Ingress.forward_and_mirror" if mode == "resubmit-mirror" else "Ingress.forward"
    for resubmit_flag, action in zip(RESUBMIT_FLAGS, (first_pass_action, second_pass_action)):
        key = passes_tbl.make_key([gc.KeyTuple("ig_intr_md.resubmit_flag", resubmit_flag)])
        write_entry(passes_tbl, key, passes_tbl.make_data([gc.DataTuple("$COUNTER_SPEC_PKTS", 0)], action))
    sink_tbl = bfrt_info.table_get("Egress.mirror_sink_tbl")
    for _, key in sink_tbl.entry_get(ALL_PIPES, [], {"from_hw": False}):
        if key:
            sink_tbl.entry_mod(ALL_PIPES, [key], [sink_tbl.make_data([gc.DataTuple("$COUNTER_SPEC_PKTS", 0)], "Egress.count_and_drop")])
    print(f"Mode {mode}")


def run_mirror_to(bfrt_info, ports: Ports, front_panel_port: int) -> None:
    ports.enable([front_panel_port])
    dev_port = ports.dev_port(front_panel_port)

    mirror_cfg = bfrt_info.table_get("$mirror.cfg")
    write_entry(
        mirror_cfg,
        mirror_cfg.make_key([gc.KeyTuple("$sid", MIRROR_SESSION)]),
        mirror_cfg.make_data(
            [
                gc.DataTuple("$direction", str_val="INGRESS"),
                gc.DataTuple("$session_enable", bool_val=True),
                gc.DataTuple("$ucast_egress_port", dev_port),
                gc.DataTuple("$ucast_egress_port_valid", bool_val=True),
                gc.DataTuple("$max_pkt_len", MIRROR_MAX_PKT_LEN),
            ],
            "$normal",
        ),
    )

    sink_tbl = bfrt_info.table_get("Egress.mirror_sink_tbl")
    key = sink_tbl.make_key([gc.KeyTuple("eg_intr_md.egress_port", dev_port)])
    write_entry(sink_tbl, key, sink_tbl.make_data([gc.DataTuple("$COUNTER_SPEC_PKTS", 0)], "Egress.count_and_drop"))
    print(f"Mirror session {MIRROR_SESSION} -> port {front_panel_port}")


def run_mirrored(bfrt_info) -> None:
    sink_tbl = bfrt_info.table_get("Egress.mirror_sink_tbl")
    total = sum(data.to_dict()["$COUNTER_SPEC_PKTS"] for data, key in sink_tbl.entry_get(ALL_PIPES, [], {"from_hw": True}) if key)
    print(f"mirrored:{total}")


def run_passes(bfrt_info) -> None:
    passes_tbl = bfrt_info.table_get("Ingress.passes_tbl")
    keys = [passes_tbl.make_key([gc.KeyTuple("ig_intr_md.resubmit_flag", flag)]) for flag in RESUBMIT_FLAGS]
    for data, key in passes_tbl.entry_get(ALL_PIPES, keys, {"from_hw": True}):
        print(f"{key.to_dict()['ig_intr_md.resubmit_flag']['value'] + 1}:{data.to_dict()['$COUNTER_SPEC_PKTS']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    subparsers = parser.add_subparsers(dest="operation", required=True)

    ports_parser = subparsers.add_parser("ports")
    ports_parser.add_argument("front_panel_ports", type=int, nargs="+")

    setup_parser = subparsers.add_parser("setup")
    setup_parser.add_argument("--enable", type=int, nargs="*", default=[])
    setup_parser.add_argument("--route", type=int, nargs=2, action="append", default=[])

    mode_parser = subparsers.add_parser("mode")
    mode_parser.add_argument("mode", choices=sorted(FIRST_PASS_ACTION_PER_MODE))

    broadcast_parser = subparsers.add_parser("broadcast")
    broadcast_parser.add_argument("front_panel_ports", type=int, nargs="+")
    broadcast_parser.add_argument("--copies", type=int, default=1)

    subparsers.add_parser("passes")

    mirror_to_parser = subparsers.add_parser("mirror-to")
    mirror_to_parser.add_argument("front_panel_port", type=int)

    subparsers.add_parser("mirrored")

    args = parser.parse_args()

    client = gc.ClientInterface(GRPC_SERVER, client_id=0, device_id=0)
    # Sessions left to the client's destructor pile up in bf_switchd: close each explicitly.
    try:
        client.bind_pipeline_config(P4_PROGRAM_NAME)
        bfrt_info = client.bfrt_info_get(P4_PROGRAM_NAME)
        ports = Ports(bfrt_info)

        if args.operation == "ports":
            run_ports(ports, args.front_panel_ports)
        elif args.operation == "setup":
            run_setup(bfrt_info, ports, args.enable, [tuple(r) for r in args.route])
        elif args.operation == "mode":
            run_mode(bfrt_info, args.mode)
        elif args.operation == "mirror-to":
            run_mirror_to(bfrt_info, ports, args.front_panel_port)
        elif args.operation == "mirrored":
            run_mirrored(bfrt_info)
        elif args.operation == "broadcast":
            run_broadcast(bfrt_info, ports, args.front_panel_ports, args.copies)
        elif args.operation == "passes":
            run_passes(bfrt_info)
    finally:
        client.tear_down_stream()


if __name__ == "__main__":
    main()
