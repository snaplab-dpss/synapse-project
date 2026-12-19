#pragma once

#include <vector>
#include <optional>
#include <map>
#include <unordered_map>
#include <unordered_set>

#include <LibCore/Types.h>
#include <LibBDD/Nodes/Node.h>
#include <LibSynapse/Target.h>

namespace LibSynapse {

// Depth values start from 0.
// Depth 0 would be coming from the first recirculation, depth 1 the second, etc.
using recirculation_depth_t = u8;

struct port_ingress_t {
  hit_rate_t global;
  hit_rate_t controller;
  std::map<recirculation_depth_t, hit_rate_t> recirc;

  port_ingress_t();

  port_ingress_t(const port_ingress_t &other);
  port_ingress_t(port_ingress_t &&other);

  port_ingress_t &operator=(const port_ingress_t &other);
  port_ingress_t &operator+=(const port_ingress_t &other);

  hit_rate_t get_total_hr() const;
  hit_rate_t get_hr_at_recirc_depth(u8 depth) const;

  void scale(double factor);
};

std::ostream &operator<<(std::ostream &os, const port_ingress_t &ingress);

struct controller_state_updates_t {
  double keys_per_sec_in_profile;
  double tables_written_per_key;
  double tables_expired_per_key;
  std::vector<addr_t> objs_written_per_key;
  double key_idle_timeout_sec;
  double key_pps_in_profile;
  std::optional<double> max_key_pps_to_controller;
  bool waiting_packets_lost;
};

struct switch_lookup_tables_t {
  double tables;
  double expiring_tables;
};

class PerfOracle {
private:
  std::unordered_map<u16, bps_t> front_panel_ports_capacities;
  std::unordered_map<u16, bps_t> recirculation_ports_capacities;
  pps_t max_switch_capacity;
  pps_t controller_state_updates_capacity;
  bytes_t avg_pkt_size;
  pps_t profile_pps;
  pps_t controller_packet_io_capacity;
  time_ns_t controller_table_entry_update_time;
  time_ns_t controller_full_queue_wait;
  std::vector<controller_state_updates_t> controller_state_updates;
  std::unordered_map<LibBDD::bdd_node_id_t, controller_state_updates_t> state_updates_at_hand_off;
  struct switch_lookup_t {
    std::unordered_set<addr_t> objs;
    switch_lookup_tables_t tables;
  };
  std::map<LibBDD::bdd_node_id_t, switch_lookup_t> switch_lookups;

  // All traffic is either (1) forwarded or (2) dropped. Even controller traffic
  // is, sooner or later, forwarded throught the switch. As such, unaccounted
  // ingress is all traffic for which no decisions of forwarding or dropping were
  // made yet.
  hit_rate_t unaccounted_ingress;

  // Typical front-panel ports on the switch.
  std::unordered_map<u16, port_ingress_t> ports_ingress;

  // Recirculation ports. These don't count towards the accounted traffic. They
  // serve only to calculate the throughput bottlenecks inside the switch.
  // We simplify by considering a single recirculation ingress, but during the
  // actual calculation we split this into multiple independent pipes.
  port_ingress_t recirc_ports_ingress;

  // Similarly to the recirculation ports, this serves only to calculate the
  // controller bottleneck, and does not count towards the egress traffic.
  port_ingress_t controller_ingress;

  // Dropped traffic is important for the final egress throughput calculation.
  hit_rate_t dropped_ingress;
  hit_rate_t controller_dropped_ingress;

  // Controller traffic whose packets a punt gate forwards when it refuses them: they don't wait
  // for the controller.
  hit_rate_t controller_ingress_forwarded_past_gate;

public:
  PerfOracle(const targets_config_t &targest_config, bytes_t avg_pkt_size, pps_t profile_pps);

  PerfOracle(const PerfOracle &other);
  PerfOracle(PerfOracle &&other);

  PerfOracle &operator=(const PerfOracle &other);

  void add_fwd_traffic(u16 port, const port_ingress_t &ingress);
  void add_fwd_traffic(u16 port, hit_rate_t hr);

  void add_recirculated_traffic(const port_ingress_t &ingress);
  void add_recirculated_traffic(hit_rate_t hr);

  void add_controller_traffic(const port_ingress_t &ingress);
  void add_controller_traffic(hit_rate_t hr);
  void add_controller_traffic_forwarded_past_gate(hit_rate_t hr);
  void add_controller_state_updates(const controller_state_updates_t &updates);
  void set_state_updates_at_hand_off(LibBDD::bdd_node_id_t hand_off, const controller_state_updates_t &updates);
  std::optional<controller_state_updates_t> get_state_updates_at_hand_off(LibBDD::bdd_node_id_t hand_off) const;
  void add_switch_lookup(LibBDD::bdd_node_id_t node, addr_t obj, const switch_lookup_tables_t &tables);
  bool has_switch_lookup(addr_t obj) const;

  void add_dropped_traffic(hit_rate_t hr);
  void add_controller_dropped_traffic(hit_rate_t hr);

  pps_t get_max_input_pps() const;
  bps_t get_max_input_bps() const;
  pps_t get_controller_capacity() const { return controller_state_updates_capacity; }

  hit_rate_t get_dropped_ingress() const { return dropped_ingress; }
  hit_rate_t get_total_controller_ingress() const { return controller_ingress.get_total_hr(); }

  // We optimistically assume the controller traffic will not bottleneck any
  // of the front-panel ports. We do this by forwarding the entire controller
  // traffic to a mock port.
  //
  // We do this optimistic assumption because otherwise sending to the
  // controller has no real immediate impact on the tput unless it is
  // bottlenecked. We use the controller traffic as a way to calculate the
  // tput that will ultimately be passed through a front-panel port. The
  // problem is that aggregate tput requires forwarding decisions to be made,
  // and these are not made at the time of sending to the controller (yet).
  //
  // One other way to solve this would be to lookahead during speculation and
  // speculatively execute all the forwarding operations, but this would be
  // logic very specific to the SendToController module.
  pps_t estimate_tput(pps_t ingress) const;

  pps_t find_stable_tput(pps_t ingress) const;

  void debug() const;
  void assert_final_state() const;

private:
  // Fractional packets on purpose: see get_recirculated_egress.
  double estimate_tput_exact(pps_t ingress) const;
  std::vector<double> get_recirculated_egress(pps_t ingress) const;
  std::optional<switch_lookup_tables_t> get_written_tables(const controller_state_updates_t &updates) const;
};

} // namespace LibSynapse