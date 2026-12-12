#!/usr/bin/env python3

import bfrt_grpc.client as gc
import argparse
import time
import sys

GRPC_SERVER_IP = "127.0.0.1"
GRPC_SERVER_PORT = 50052
P4_PROGRAM_NAME = "traffic-generator"
DEFAULT_PORT_SPEED = 100

FRONT_PANEL_PORTS = [p for p in range(1, 33)]
TG_PORT = 1
DUT_CONNECTED_PORTS = [p for p in range(3, 33)]

# This is to enforce different flows in different DUT pipes.
TG_DEV_PORT_TO_DUT_PIPE = {
    132: 1,
    140: 1,
    148: 1,
    156: 1,
    164: 1,
    172: 1,
    180: 1,
    188: 1,
    56: 2,
    48: 2,
    40: 2,
    32: 2,
    24: 2,
    16: 2,
    8: 2,
    0: 2,
    4: 3,
    12: 3,
    20: 3,
    28: 3,
    36: 3,
    44: 3,
    52: 3,
    60: 3,
    184: 0,
    176: 0,
    168: 0,
    160: 0,
    144: 0,
    152: 0,
    128: 0,
    136: 0,
}

assert TG_PORT in FRONT_PANEL_PORTS
assert all([p in FRONT_PANEL_PORTS for p in DUT_CONNECTED_PORTS])
assert all([p != TG_PORT for p in DUT_CONNECTED_PORTS])

CONFIGURATIONS = {
    # 30 LANs
    "echo": {
        "broadcast": DUT_CONNECTED_PORTS,
        "symmetric": [],
        "route": [],
    },
    # 30 LANs
    "fwd": {
        "broadcast": [3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31],
        "symmetric": [4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30, 32],
        "route": [],
    },
    # 15 LANs + 15 WANs
    "fw": {
        "broadcast": [3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31],
        "symmetric": [4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30, 32],
        "route": [],
    },
    # 15 LANs + 15 WANs
    "nat": {
        "broadcast": [3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31],
        "symmetric": [4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30, 32],
        "route": [],
    },
    # 30 clients + 1 server
    # The server is connected to the DUT, the clients are connected to the TG.
    "kvs": {
        "broadcast": DUT_CONNECTED_PORTS,
        "symmetric": [],
        "route": [],
    },
}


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
                    gc.DataTuple("$PORT_ENABLE", bool_val=False),
                ]
            )

            self.port_table.entry_add(target, [key], [data])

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

    def get_ports_state(self, dev_ports):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        resp = self.port_table.entry_get(
            target,
            [self.port_table.make_key([gc.KeyTuple("$DEV_PORT", dev_port)]) for dev_port in dev_ports],
            {"from_hw": True},
        )

        state = {}
        for entry in resp:
            data = entry[0].to_dict()
            key = entry[1].to_dict()

            dev_port = key["$DEV_PORT"]["value"]
            speed = data["$SPEED"]
            fec = data["$FEC"]
            port_enable = data["$PORT_ENABLE"]
            loopback_mode = data["$LOOPBACK_MODE"]
            port_up = data["$PORT_UP"]
            # BF_MEDIA_TYPE_UNKNOWN means no cable/transceiver is detected in the
            # port; COPPER/OPTICAL means a cable is present (even if link is down).
            media_type = data["$MEDIA_TYPE"]

            state[dev_port] = {
                "speed": speed,
                "fec": fec,
                "loopback_mode": loopback_mode,
                "port_enable": port_enable,
                "port_up": port_up,
                "media_type": media_type,
            }

        return state

    def get_ports_stats(self, dev_ports):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        resp = self.port_stat.entry_get(
            target,
            [self.port_table.make_key([gc.KeyTuple("$DEV_PORT", dev_port)]) for dev_port in dev_ports],
            {"from_hw": True},
        )

        stats = {}
        for entry in resp:
            data = entry[0].to_dict()
            key = entry[1].to_dict()

            dev_port = key["$DEV_PORT"]["value"]
            FramesTransmittedOK = data["$FramesTransmittedOK"]
            FramesReceivedOK = data["$FramesReceivedOK"]

            stats[dev_port] = {
                "FramesReceivedOK": FramesReceivedOK,
                "FramesTransmittedOK": FramesTransmittedOK,
            }

        return stats


class Router:
    def __init__(self, bfrt_info):
        self.router = bfrt_info.table_get("Ingress.router_tbl")

    def clear(self):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)
        for _, key in self.router.entry_get(target, [], {"from_hw": False}):
            if key:
                self.router.entry_del(target, [key])

    def add_route_tg_entry(self, dev_port):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)
        self.router.entry_add(
            target,
            [
                self.router.make_key(
                    [
                        gc.KeyTuple("ig_intr_md.ingress_port", dev_port),
                    ]
                )
            ],
            [self.router.make_data([], "Ingress.route_tg")],
        )

    def add_route_symmetric_response(self, dev_port):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)
        self.router.entry_add(
            target,
            [
                self.router.make_key(
                    [
                        gc.KeyTuple("ig_intr_md.ingress_port", dev_port),
                    ]
                )
            ],
            [self.router.make_data([], "Ingress.route_symmetric_response")],
        )

    def add_forward_entry(self, ingress_dev_port, egress_dev_port):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)
        self.router.entry_add(
            target,
            [
                self.router.make_key(
                    [
                        gc.KeyTuple("ig_intr_md.ingress_port", ingress_dev_port),
                    ]
                )
            ],
            [
                self.router.make_data(
                    [
                        gc.DataTuple("port", egress_dev_port),
                    ],
                    "Ingress.forward",
                )
            ],
        )


class PacketModifier:
    def __init__(self, bfrt_info):
        self.packet_modifier = bfrt_info.table_get("Egress.packet_modifier_tbl")

    def clear(self):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)
        for _, key in self.packet_modifier.entry_get(target, [], {"from_hw": False}):
            if key:
                self.packet_modifier.entry_del(target, [key])

    def add_modify_packet_entry(self, egress_dev_port, prefix_value):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)
        self.packet_modifier.entry_add(
            target,
            [
                self.packet_modifier.make_key(
                    [
                        gc.KeyTuple("eg_intr_md.egress_port", egress_dev_port),
                    ]
                )
            ],
            [
                self.packet_modifier.make_data(
                    [
                        gc.DataTuple("value", prefix_value),
                    ],
                    "Egress.modify_packet",
                )
            ],
        )


class Multicaster:
    def __init__(self, bfrt_info):
        self.mgid_table = bfrt_info.table_get("$pre.mgid")
        self.node_table = bfrt_info.table_get("$pre.node")
        self.ecmp_table = bfrt_info.table_get("$pre.ecmp")
        self.lag_table = bfrt_info.table_get("$pre.lag")
        self.prune_table = bfrt_info.table_get("$pre.prune")
        self.port_table = bfrt_info.table_get("$pre.port")

    def setup_multicast(self, dev_ports):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        mg_id = 1
        l1_id = 1
        rid = 5

        try:
            self.node_table.entry_add(
                target,
                [
                    self.node_table.make_key(
                        [
                            gc.KeyTuple("$MULTICAST_NODE_ID", l1_id),
                        ]
                    )
                ],
                [
                    self.node_table.make_data(
                        [
                            gc.DataTuple("$MULTICAST_RID", rid),
                            gc.DataTuple("$MULTICAST_LAG_ID", int_arr_val=[]),
                            gc.DataTuple("$DEV_PORT", int_arr_val=dev_ports),
                        ]
                    )
                ],
            )

            self.mgid_table.entry_add(
                target,
                [
                    self.mgid_table.make_key(
                        [
                            gc.KeyTuple("$MGID", mg_id),
                        ]
                    )
                ],
                [
                    self.mgid_table.make_data(
                        [
                            gc.DataTuple("$MULTICAST_NODE_ID", int_arr_val=[l1_id]),
                            gc.DataTuple("$MULTICAST_NODE_L1_XID_VALID", bool_arr_val=[0]),
                            gc.DataTuple("$MULTICAST_NODE_L1_XID", int_arr_val=[0]),
                        ]
                    )
                ],
            )
        except:
            self.node_table.entry_mod(
                target,
                [
                    self.node_table.make_key(
                        [
                            gc.KeyTuple("$MULTICAST_NODE_ID", l1_id),
                        ]
                    )
                ],
                [
                    self.node_table.make_data(
                        [
                            gc.DataTuple("$MULTICAST_RID", rid),
                            gc.DataTuple("$MULTICAST_LAG_ID", int_arr_val=[]),
                            gc.DataTuple("$DEV_PORT", int_arr_val=dev_ports),
                        ]
                    )
                ],
            )


class Counters:
    def __init__(self, bfrt_info):
        self.in_counter = bfrt_info.table_get("Ingress.in_counter")
        self.out_counter = bfrt_info.table_get("Egress.out_counter")

    def get_stats(self, dev_ports):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        in_counter_resp = self.in_counter.entry_get(
            target,
            [self.in_counter.make_key([gc.KeyTuple("$COUNTER_INDEX", dev_port)]) for dev_port in dev_ports],
            {"from_hw": True},
        )

        out_counter_resp = self.out_counter.entry_get(
            target,
            [self.out_counter.make_key([gc.KeyTuple("$COUNTER_INDEX", dev_port)]) for dev_port in dev_ports],
            {"from_hw": True},
        )

        stats = {}

        for in_counter_entry, out_counter_entry in zip(in_counter_resp, out_counter_resp):
            in_counter_data = in_counter_entry[0].to_dict()
            in_counter_key = in_counter_entry[1].to_dict()

            out_counter_data = out_counter_entry[0].to_dict()
            out_counter_key = out_counter_entry[1].to_dict()

            in_dev_port = in_counter_key["$COUNTER_INDEX"]["value"]
            in_pkts = in_counter_data["$COUNTER_SPEC_PKTS"]
            in_bytes = in_counter_data["$COUNTER_SPEC_BYTES"]

            out_dev_port = out_counter_key["$COUNTER_INDEX"]["value"]
            out_pkts = out_counter_data["$COUNTER_SPEC_PKTS"]
            out_bytes = out_counter_data["$COUNTER_SPEC_BYTES"]

            for port in [in_dev_port, out_dev_port]:
                if port not in stats:
                    stats[port] = {"rx_pkts": 0, "rx_bytes": 0, "tx_pkts": 0, "tx_bytes": 0}

            stats[in_dev_port]["rx_pkts"] = in_pkts
            stats[in_dev_port]["rx_bytes"] = in_bytes

            stats[out_dev_port]["tx_pkts"] = out_pkts
            stats[out_dev_port]["tx_bytes"] = out_bytes

        return stats

    def clear_stats(self, dev_ports):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        self.in_counter.entry_mod(
            target,
            [self.in_counter.make_key([gc.KeyTuple("$COUNTER_INDEX", dev_port)]) for dev_port in dev_ports],
            [
                self.in_counter.make_data(
                    [
                        gc.DataTuple("$COUNTER_SPEC_BYTES", 0),
                        gc.DataTuple("$COUNTER_SPEC_PKTS", 0),
                    ]
                )
                for _ in dev_ports
            ],
        )

        self.out_counter.entry_mod(
            target,
            [self.out_counter.make_key([gc.KeyTuple("$COUNTER_INDEX", dev_port)]) for dev_port in dev_ports],
            [
                self.out_counter.make_data(
                    [
                        gc.DataTuple("$COUNTER_SPEC_BYTES", 0),
                        gc.DataTuple("$COUNTER_SPEC_PKTS", 0),
                    ]
                )
                for _ in dev_ports
            ],
        )


class FlowsCMS:
    def __init__(self, bfrt_info):
        self.flows_cms_row_0 = bfrt_info.table_get("Egress.flows_cms_row_0")
        self.flows_cms_row_1 = bfrt_info.table_get("Egress.flows_cms_row_1")
        self.flows_cms_row_2 = bfrt_info.table_get("Egress.flows_cms_row_2")
        self.flows_cms_row_3 = bfrt_info.table_get("Egress.flows_cms_row_3")
        self.flows_cms_row_4 = bfrt_info.table_get("Egress.flows_cms_row_4")
        self.total_flows = bfrt_info.table_get("Egress.total_flows")

    def get_total_flows(self):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        total_flows_resp = self.total_flows.entry_get(
            target,
            [self.total_flows.make_key([gc.KeyTuple("$REGISTER_INDEX", 0)])],
            {"from_hw": True},
        )

        data = next(total_flows_resp)[0].to_dict()
        total_flows = data["Egress.total_flows.f1"]

        return total_flows

    def clear(self):
        target = gc.Target(device_id=0, pipe_id=0xFFFF)

        self.total_flows.entry_mod(
            target,
            [self.total_flows.make_key([gc.KeyTuple("$REGISTER_INDEX", 0)])],
            [self.total_flows.make_data([gc.DataTuple("Egress.total_flows.f1", 0)])],
        )

        self.flows_cms_row_0.entry_mod(
            target,
            [self.flows_cms_row_0.make_key([gc.KeyTuple("$REGISTER_INDEX", i)]) for i in range(65536)],
            [self.flows_cms_row_0.make_data([gc.DataTuple("Egress.flows_cms_row_0.f1", 0)]) for _ in range(65536)],
        )

        self.flows_cms_row_1.entry_mod(
            target,
            [self.flows_cms_row_1.make_key([gc.KeyTuple("$REGISTER_INDEX", i)]) for i in range(65536)],
            [self.flows_cms_row_1.make_data([gc.DataTuple("Egress.flows_cms_row_1.f1", 0)]) for _ in range(65536)],
        )

        self.flows_cms_row_2.entry_mod(
            target,
            [self.flows_cms_row_2.make_key([gc.KeyTuple("$REGISTER_INDEX", i)]) for i in range(65536)],
            [self.flows_cms_row_2.make_data([gc.DataTuple("Egress.flows_cms_row_2.f1", 0)]) for _ in range(65536)],
        )

        self.flows_cms_row_3.entry_mod(
            target,
            [self.flows_cms_row_3.make_key([gc.KeyTuple("$REGISTER_INDEX", i)]) for i in range(65536)],
            [self.flows_cms_row_3.make_data([gc.DataTuple("Egress.flows_cms_row_3.f1", 0)]) for _ in range(65536)],
        )

        self.flows_cms_row_4.entry_mod(
            target,
            [self.flows_cms_row_4.make_key([gc.KeyTuple("$REGISTER_INDEX", i)]) for i in range(65536)],
            [self.flows_cms_row_4.make_data([gc.DataTuple("Egress.flows_cms_row_4.f1", 0)]) for _ in range(65536)],
        )


def run_setup_set(bfrt_info, ports: Ports, broadcast, symmetric, route):
    router = Router(bfrt_info)
    packet_modifier = PacketModifier(bfrt_info)
    multicaster = Multicaster(bfrt_info)

    for port in FRONT_PANEL_PORTS:
        ports.add_port(port, DEFAULT_PORT_SPEED)
    print("Configured ports: {}".format(FRONT_PANEL_PORTS))

    router.clear()
    print("Cleared the router table")

    packet_modifier.clear()
    print("Cleared the packet modifier table")

    tg_dev_port = ports.get_dev_port(TG_PORT)
    router.add_route_tg_entry(tg_dev_port)
    print("Configured TG port: {}".format(TG_PORT))

    broadcast_dev_ports = [ports.get_dev_port(p) for p in broadcast]
    multicaster.setup_multicast(broadcast_dev_ports)
    print("Configured broadcasting ports: {}".format(broadcast))

    # for dev_port in broadcast_dev_ports:
    #     assert dev_port in TG_DEV_PORT_TO_DUT_PIPE
    #     prefix_value = TG_DEV_PORT_TO_DUT_PIPE[dev_port]
    #     packet_modifier.add_modify_packet_entry(dev_port, prefix_value)
    #     print("Configured packet modifier for port: {} with prefix value: {}".format(ports.get_front_panel_port(dev_port), prefix_value))

    for port in symmetric:
        dev_port = ports.get_dev_port(port)
        router.add_route_symmetric_response(dev_port)
        print("Configured symmetric port: {}".format(port))

    for ingress_port, egress_port in route:
        ingress_dev_port = ports.get_dev_port(ingress_port)
        egress_dev_port = ports.get_dev_port(egress_port)
        router.add_forward_entry(ingress_dev_port, egress_dev_port)
        print("Added forwarding rule: {} -> {}".format(ingress_port, egress_port))


def run_setup_get(ports: Ports):
    dev_ports = ports.get_dev_ports(FRONT_PANEL_PORTS).values()
    state = ports.get_ports_state(dev_ports)

    print("====== Port state report ======")
    for dev_port, port_state in state.items():
        front_panel_port = ports.get_front_panel_port(dev_port)
        speed = port_state["speed"]
        fec = port_state["fec"]
        port_enable = port_state["port_enable"]
        loopback_mode = port_state["loopback_mode"]
        port_up = port_state["port_up"]
        media_type = port_state["media_type"]
        print(
            "{}: speed={}, fec={}, loopback_mode={}, port_enable={}, port_up={}, media_type={}".format(
                front_panel_port,
                speed,
                fec,
                loopback_mode,
                1 if port_enable else 0,
                1 if port_up else 0,
                media_type,
            )
        )


def run_setup_watch(ports: Ports, duration_s, interval_s):
    """Polls the link state of every front-panel port and reports each change with the time since the watch started."""
    dev_ports = list(ports.get_dev_ports(FRONT_PANEL_PORTS).values())

    print("====== Port watch report ======")
    last_up = {}
    start = time.monotonic()
    while True:
        elapsed = time.monotonic() - start
        state = ports.get_ports_state(dev_ports)
        for dev_port, port_state in state.items():
            port_up = bool(port_state["port_up"])
            if last_up.get(dev_port) != port_up:
                print("{:.2f}: port={}, port_up={}".format(elapsed, ports.dev_to_front_panel[dev_port], 1 if port_up else 0))
                last_up[dev_port] = port_up
        sys.stdout.flush()
        if elapsed >= duration_s:
            break
        time.sleep(interval_s)
    print("====== Port watch done ======")


def run_stats(bfrt_info, ports, op, from_ports_meta_table, flows_stats):
    counters = Counters(bfrt_info)
    flows = FlowsCMS(bfrt_info)

    front_panel_to_dev = ports.get_dev_ports(FRONT_PANEL_PORTS)
    dev_ports = list(front_panel_to_dev.values())

    if op == "get":
        print("====== Stats report ======")
        if args.meta:
            # The switch host's clock at the snapshot, so a window between two reads can be measured
            # where the counters were taken rather than around the whole command.
            read_start = time.monotonic()
            stats = ports.get_ports_stats(dev_ports)
            read_end = time.monotonic()
            print("timestamp_ns:{}".format(int((read_start + read_end) / 2 * 1e9)))
            for dev_port in dev_ports:
                port_stats = stats[dev_port]
                rx_pkts = port_stats["FramesReceivedOK"]
                tx_pkts = port_stats["FramesTransmittedOK"]
                print("{}:{}:{}".format(ports.dev_to_front_panel[dev_port], rx_pkts, tx_pkts))
        else:
            stats = counters.get_stats(dev_ports)
            for dev_port in dev_ports:
                port_stats = stats[dev_port]
                rx_pkts = port_stats["rx_pkts"]
                rx_bytes = port_stats["rx_bytes"]
                tx_pkts = port_stats["tx_pkts"]
                tx_bytes = port_stats["tx_bytes"]
                print("{}:{}:{}:{}:{}".format(ports.dev_to_front_panel[dev_port], rx_pkts, rx_bytes, tx_pkts, tx_bytes))
        if flows_stats:
            total_flows = flows.get_total_flows()
            print("Total flows: {}".format(total_flows))
    elif op == "clear":
        if from_ports_meta_table:
            print("ERROR: Can't clear stats from the ports meta table")
            exit(1)
        counters.clear_stats(dev_ports)
        if flows_stats:
            flows.clear()
    else:
        print("ERROR: unknown operation {}".format(op))
        exit(1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Traffic Generator")

    subparsers = parser.add_subparsers(help="Available operations", dest="operation")

    setup_parser = subparsers.add_parser("setup")

    setup_subparsers = setup_parser.add_subparsers(dest="setup_operation")
    setup_set_parser = setup_subparsers.add_parser("set")
    setup_set_parser.add_argument("--nf", choices=CONFIGURATIONS.keys())
    setup_set_parser.add_argument("--broadcast", type=int, nargs="+", default=[])
    setup_set_parser.add_argument("--symmetric", type=int, nargs="+", default=[])
    setup_set_parser.add_argument("--route", type=int, nargs=2, action="append", default=[])

    setup_get_parser = setup_subparsers.add_parser("get")

    setup_watch_parser = setup_subparsers.add_parser("watch")
    setup_watch_parser.add_argument("--duration", type=float, required=True, help="Seconds to watch the ports for")
    setup_watch_parser.add_argument("--interval", type=float, default=0.2, help="Seconds between two reads of the port state")

    stats_parser = subparsers.add_parser("stats")
    stats_parser.add_argument("op", choices=["get", "clear"])
    stats_parser.add_argument("--meta", action="store_true", default=False)
    stats_parser.add_argument("--flows", action="store_true", default=False)

    args = parser.parse_args()

    if len(sys.argv) == 1:
        parser.print_help(sys.stderr)
        exit(1)

    if args.operation == "setup" and args.setup_operation is None:
        setup_parser.print_help()
        exit(1)

    if args.operation == "setup" and args.setup_operation == "set":
        if args.nf is None and (not args.broadcast and not args.symmetric and not args.route):
            setup_set_parser.print_help()
            exit(1)

    grpc_client = gc.ClientInterface("{}:{}".format(GRPC_SERVER_IP, GRPC_SERVER_PORT), 0, 0)
    grpc_client.bind_pipeline_config(P4_PROGRAM_NAME)
    bfrt_info = grpc_client.bfrt_info_get(P4_PROGRAM_NAME)

    ports = Ports(bfrt_info)

    if args.operation == "setup":
        if args.setup_operation == "set":
            config = (
                CONFIGURATIONS[args.nf]
                if args.nf
                else {
                    "broadcast": args.broadcast,
                    "symmetric": args.symmetric,
                    "route": [(src, dst) for src, dst in args.route],
                }
            )

            print("======== Configuration ========")
            if args.nf:
                print("NF:     {}".format(args.nf))
            print("Config: {}".format(config))
            print("==============================")

            run_setup_set(bfrt_info, ports, config["broadcast"], config["symmetric"], config["route"])
        elif args.setup_operation == "get":
            run_setup_get(ports)
        elif args.setup_operation == "watch":
            run_setup_watch(ports, args.duration, args.interval)
    elif args.operation == "stats":
        run_stats(bfrt_info, ports, args.op, args.meta, args.flows)
    else:
        args.print_help()
