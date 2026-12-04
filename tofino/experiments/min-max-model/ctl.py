#!/usr/bin/env python3
# Brings up the front-panel ports; the program needs no table entries.
import os
import sys

import bfrt_grpc.client as gc

PROGRAM = os.environ.get("TOY_PROGRAM", "salu-split-shared")

client = gc.ClientInterface("127.0.0.1:50052", 0, 0)
client.bind_pipeline_config(PROGRAM)
info = client.bfrt_info_get(PROGRAM)
target = gc.Target(device_id=0, pipe_id=0xFFFF)
port_table = info.table_get("$PORT")
hdl_table = info.table_get("$PORT_HDL_INFO")
for fp in range(1, 33):
    key = hdl_table.make_key([gc.KeyTuple("$CONN_ID", fp), gc.KeyTuple("$CHNL_ID", 0)])
    dev_port = next(hdl_table.entry_get(target, [key], {"from_hw": False}))[0].to_dict()["$DEV_PORT"]
    port_table.entry_add(
        target,
        [port_table.make_key([gc.KeyTuple("$DEV_PORT", dev_port)])],
        [port_table.make_data([gc.DataTuple("$SPEED", str_val="BF_SPEED_100G"), gc.DataTuple("$FEC", str_val="BF_FEC_TYP_RS"),
                               gc.DataTuple("$PORT_ENABLE", bool_val=True)])],
    )
print("ports up")
sys.exit(0)
