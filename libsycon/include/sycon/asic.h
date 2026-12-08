#pragma once

#include "util.h"

namespace sycon {

void init_switchd();
void configure_dev();
void register_pcie_pkt_ops();

// What handling the packets sent to the controller has cost since it started. A packet's time is
// split between running the NF's code on it (which queues its switch operations) and committing
// the transaction that applies them.
struct cpu_stats_t {
  u64 pkts;
  u64 aborted;
  u64 nf_ns;
  u64 commit_ns;
};

cpu_stats_t get_cpu_stats();

u16 asic_get_dev_port(u16 front_panel_port);
u16 asic_get_cpu_port();
u16 asic_get_front_panel_port_from_dev_port(u16 dev_port);
u64 asic_get_port_rx(u16 dev_port);
u64 asic_get_port_tx(u16 dev_port);
u16 asic_dev_port_to_pipe(u16 dev_port);
void asic_reset_port_stats();

} // namespace sycon