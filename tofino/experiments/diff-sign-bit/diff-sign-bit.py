#!/usr/bin/env python3
"""Enables front-panel ports for the program named by --program, which needs nothing else at run time.

  ports PORT...    enable the ports
"""

from __future__ import annotations

import argparse

import bfrt_grpc.client as gc

GRPC_SERVER = "127.0.0.1:50052"
PORT_SPEED = "BF_SPEED_100G"
PORT_FEC = "BF_FEC_TYP_RS"
ALL_PIPES = gc.Target(device_id=0, pipe_id=0xFFFF)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    subparsers = parser.add_subparsers(dest="operation", required=True)
    parser.add_argument("--program", required=True)
    ports_parser = subparsers.add_parser("ports")
    ports_parser.add_argument("front_panel_ports", type=int, nargs="+")
    args = parser.parse_args()

    client = gc.ClientInterface(GRPC_SERVER, client_id=0, device_id=0)
    try:
        client.bind_pipeline_config(args.program)
        bfrt_info = client.bfrt_info_get(args.program)
        port_table = bfrt_info.table_get("$PORT")
        port_hdl_info_table = bfrt_info.table_get("$PORT_HDL_INFO")
        for front_panel_port in args.front_panel_ports:
            hdl_key = port_hdl_info_table.make_key([gc.KeyTuple("$CONN_ID", front_panel_port), gc.KeyTuple("$CHNL_ID", 0)])
            dev_port = next(port_hdl_info_table.entry_get(ALL_PIPES, [hdl_key], {"from_hw": False}))[0].to_dict()["$DEV_PORT"]
            key = port_table.make_key([gc.KeyTuple("$DEV_PORT", dev_port)])
            data = port_table.make_data(
                [gc.DataTuple("$SPEED", str_val=PORT_SPEED), gc.DataTuple("$FEC", str_val=PORT_FEC), gc.DataTuple("$PORT_ENABLE", bool_val=True)]
            )
            try:
                port_table.entry_add(ALL_PIPES, [key], [data])
            except gc.BfruntimeReadWriteRpcException:
                port_table.entry_mod(ALL_PIPES, [key], [data])
            print(f"Enabled port {front_panel_port}")
    finally:
        client.tear_down_stream()


if __name__ == "__main__":
    main()
