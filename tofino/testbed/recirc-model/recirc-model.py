#!/usr/bin/env python3
"""Controller for recirc-model.p4.

  ports FP...                       print front-panel:dev-port:pipe for each front-panel port
  setup [--enable FP...] [--route IN OUT ...]
                                    bring the --enable ports up, and send each input to its output
                                    through the recirculation port of the first input's pipe
  fractions --s0 X --s1 Y           recirculate a fraction X of the packets a second time, and a
                                    fraction Y of those a third time (restarts both counters)
  departures [--clear]              print trips:packets for the packets that left after 1, 2 and 3
                                    trips through the recirculation port
"""

from __future__ import annotations

import argparse
import sys

import bfrt_grpc.client as gc

GRPC_SERVER = "127.0.0.1:50052"
P4_PROGRAM_NAME = "recirc-model"
PORT_SPEED = "BF_SPEED_100G"
PORT_FEC = "BF_FEC_TYP_RS"

# Mirrors PERIOD in recirc-model.p4.
PERIOD = 20

# How many trips through the recirculation port a packet can make before it leaves.
TRIPS = (1, 2, 3)

TOFINO2_RECIRCULATION_PORT_PER_PIPE = {0: 6, 1: 128, 2: 256, 3: 384}

ALL_PIPES = gc.Target(device_id=0, pipe_id=0xFFFF)


def pipe_of(dev_port):
    return dev_port >> 7


def recirculating_counter_values(fraction):
    """The counter values that recirculate, spread evenly over the period rather than bunched.

    Value i recirculates when floor((i + 1) k / PERIOD) > floor(i k / PERIOD), so any window of
    consecutive packets holds as close to k/PERIOD of them as an integer count can.
    """
    k = round(fraction * PERIOD)
    if abs(k / PERIOD - fraction) > 1e-9:
        sys.exit(f"ERROR: {fraction} is not a multiple of 1/{PERIOD}")
    return [i for i in range(PERIOD) if ((i + 1) * k) // PERIOD > (i * k) // PERIOD]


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
    routed = {p for route in routes for p in route}
    if enable:
        ports.enable(sorted(set(enable)))
        print(f"Enabled ports {sorted(set(enable))}")
    if not routes:
        return

    # Any pipe can send to any recirculation port, and every bit of per-pipe state (counters,
    # fraction tables) is used after the first trip, in the recirculation port's pipe: inputs and
    # outputs may be in any pipe.
    dev_ports = {p: ports.dev_port(p) for p in routed}
    pipe = pipe_of(dev_ports[routes[0][0]])
    recirc_port = TOFINO2_RECIRCULATION_PORT_PER_PIPE[pipe]

    ports_tbl = bfrt_info.table_get("Ingress.ports_tbl")
    ports_tbl.entry_del(ALL_PIPES, [])
    for in_port, out_port in routes:
        key = ports_tbl.make_key([gc.KeyTuple("hdr.recirc.in_port", dev_ports[in_port])])
        data = ports_tbl.make_data(
            [gc.DataTuple("recirc_port", recirc_port), gc.DataTuple("out_port", dev_ports[out_port])],
            "Ingress.set_ports",
        )
        ports_tbl.entry_add(ALL_PIPES, [key], [data])
        print(f"Route {in_port} (dev {dev_ports[in_port]}) -> recirculation port {recirc_port} (pipe {pipe}) -> {out_port} (dev {dev_ports[out_port]})")

    write_departures(bfrt_info, 0)


def run_fractions(bfrt_info, s0: float, s1: float) -> None:
    for level, fraction in ((0, s0), (1, s1)):
        table = bfrt_info.table_get(f"Ingress.s{level}_tbl")
        recirculating = set(recirculating_counter_values(fraction))
        for value in range(PERIOD):
            key = table.make_key([gc.KeyTuple("meta.counter", value)])
            action = "Ingress.recirc" if value in recirculating else "Ingress.no_recirc"
            write_entry(table, key, table.make_data([], action))
        print(f"s{level}={fraction}: counter values {sorted(recirculating)} of 0..{PERIOD - 1} recirculate")

        register = bfrt_info.table_get(f"Ingress.s{level}_counter")
        register.entry_mod(
            ALL_PIPES,
            [register.make_key([gc.KeyTuple("$REGISTER_INDEX", 0)])],
            [register.make_data([gc.DataTuple(f"Ingress.s{level}_counter.f1", 0)])],
        )


def write_departures(bfrt_info, packets):
    departures = bfrt_info.table_get("Ingress.departures_tbl")
    for trips in TRIPS:
        key = departures.make_key([gc.KeyTuple("hdr.recirc.times", trips)])
        data = departures.make_data([gc.DataTuple("$COUNTER_SPEC_PKTS", packets)], "Ingress.departed")
        write_entry(departures, key, data)


def run_departures(bfrt_info, clear):
    if clear:
        write_departures(bfrt_info, 0)
        return
    departures = bfrt_info.table_get("Ingress.departures_tbl")
    keys = [departures.make_key([gc.KeyTuple("hdr.recirc.times", trips)]) for trips in TRIPS]
    for data, key in departures.entry_get(ALL_PIPES, keys, {"from_hw": True}):
        print(f"{key.to_dict()['hdr.recirc.times']['value']}:{data.to_dict()['$COUNTER_SPEC_PKTS']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    subparsers = parser.add_subparsers(dest="operation", required=True)

    ports_parser = subparsers.add_parser("ports")
    ports_parser.add_argument("front_panel_ports", type=int, nargs="+")

    setup_parser = subparsers.add_parser("setup")
    setup_parser.add_argument("--enable", type=int, nargs="*", default=[])
    setup_parser.add_argument("--route", type=int, nargs=2, action="append", default=[])

    fractions_parser = subparsers.add_parser("fractions")
    fractions_parser.add_argument("--s0", type=float, required=True)
    fractions_parser.add_argument("--s1", type=float, required=True)

    departures_parser = subparsers.add_parser("departures")
    departures_parser.add_argument("--clear", action="store_true")

    args = parser.parse_args()

    client = gc.ClientInterface(GRPC_SERVER, client_id=0, device_id=0)
    # bf_switchd stopped answering after ~1150 sessions left to the client's destructor at exit
    # (2026-12-04): a sweep opens one per call, so each is closed explicitly.
    try:
        client.bind_pipeline_config(P4_PROGRAM_NAME)
        bfrt_info = client.bfrt_info_get(P4_PROGRAM_NAME)
        ports = Ports(bfrt_info)

        if args.operation == "ports":
            run_ports(ports, args.front_panel_ports)
        elif args.operation == "setup":
            run_setup(bfrt_info, ports, args.enable, [tuple(r) for r in args.route])
        elif args.operation == "fractions":
            run_fractions(bfrt_info, args.s0, args.s1)
        elif args.operation == "departures":
            run_departures(bfrt_info, args.clear)
    finally:
        client.tear_down_stream()


if __name__ == "__main__":
    main()
