#include <LibSynapse/PerfOracle.h>
#include <LibCore/Debug.h>
#include <LibCore/Math.h>

#include <cmath>
#include <iomanip>

namespace LibSynapse {

using LibCore::bps2pps;
using LibCore::newton_root_finder;
using LibCore::pps2bps;
using LibCore::tput2str;

namespace {

std::unordered_map<u16, bps_t> get_front_panel_port_capacities(const Tofino::tna_config_t tna_config) {
  std::unordered_map<u16, bps_t> capacities;
  for (const Tofino::tofino_port_t &port : tna_config.ports) {
    capacities.insert({port.nf_device, port.capacity});
  }
  return capacities;
}

std::unordered_map<u16, bps_t> get_recirculation_port_capacities(const Tofino::tna_config_t tna_config) {
  std::unordered_map<u16, bps_t> capacities;
  for (const Tofino::tofino_recirculation_port_t &port : tna_config.recirculation_ports) {
    capacities.insert({port.dev_port, port.capacity});
  }
  return capacities;
}

} // namespace

port_ingress_t::port_ingress_t() : global(0), controller(0) {}

port_ingress_t::port_ingress_t(const port_ingress_t &other) : global(other.global), controller(other.controller), recirc(other.recirc) {}

port_ingress_t::port_ingress_t(port_ingress_t &&other)
    : global(std::move(other.global)), controller(std::move(other.controller)), recirc(std::move(other.recirc)) {}

port_ingress_t &port_ingress_t::operator=(const port_ingress_t &other) {
  if (this == &other) {
    return *this;
  }

  global     = other.global;
  controller = other.controller;
  recirc     = other.recirc;

  return *this;
}

port_ingress_t &port_ingress_t::operator+=(const port_ingress_t &other) {
  global     = global + other.global;
  controller = controller + other.controller;

  for (const auto &[recirc_depth, hr] : other.recirc) {
    if (!recirc.contains(recirc_depth)) {
      recirc.insert({recirc_depth, hr});
    } else {
      hit_rate_t &recirc_hr = recirc.at(recirc_depth);
      recirc_hr             = recirc_hr + hr;
    }
  }

  return *this;
}

hit_rate_t port_ingress_t::get_total_hr() const {
  hit_rate_t total_hr = global + controller;
  for (const auto &[_, hr] : recirc) {
    total_hr = total_hr + hr;
  }
  return total_hr;
}

hit_rate_t port_ingress_t::get_hr_at_recirc_depth(u8 depth) const {
  hit_rate_t total_hr = 0_hr;

  for (const auto &[rport_depth, hr] : recirc) {
    if (rport_depth == depth) {
      total_hr = total_hr + hr;
    }
  }

  return total_hr;
}

void port_ingress_t::scale(double factor) {
  global     = global * factor;
  controller = controller * factor;
  for (auto &[_, hr] : recirc) {
    hr = hr * factor;
  }
}

PerfOracle::PerfOracle(const targets_config_t &targets_config, bytes_t _avg_pkt_size, pps_t _profile_pps)
    : front_panel_ports_capacities(get_front_panel_port_capacities(targets_config.tofino_config)),
      recirculation_ports_capacities(get_recirculation_port_capacities(targets_config.tofino_config)),
      max_switch_capacity(targets_config.tofino_config.properties.max_capacity),
      controller_state_updates_capacity(targets_config.controller_state_updates_capacity), avg_pkt_size(_avg_pkt_size), profile_pps(_profile_pps),
      controller_packet_io_capacity(targets_config.controller_packet_io_capacity),
      controller_table_entry_update_time(targets_config.controller_table_entry_update_time),
      controller_full_queue_wait(targets_config.controller_full_queue_wait),

      unaccounted_ingress(1), dropped_ingress(0), controller_dropped_ingress(0), controller_ingress_forwarded_past_gate(0) {
  for (auto [port, capacity] : front_panel_ports_capacities) {
    ports_ingress[port] = port_ingress_t();
  }
}

PerfOracle::PerfOracle(const PerfOracle &other)
    : front_panel_ports_capacities(other.front_panel_ports_capacities), recirculation_ports_capacities(other.recirculation_ports_capacities),
      max_switch_capacity(other.max_switch_capacity), controller_state_updates_capacity(other.controller_state_updates_capacity),
      avg_pkt_size(other.avg_pkt_size), profile_pps(other.profile_pps), controller_packet_io_capacity(other.controller_packet_io_capacity),
      controller_table_entry_update_time(other.controller_table_entry_update_time), controller_full_queue_wait(other.controller_full_queue_wait),
      controller_state_updates(other.controller_state_updates), state_updates_at_hand_off(other.state_updates_at_hand_off),
      switch_lookups(other.switch_lookups),

      unaccounted_ingress(other.unaccounted_ingress), ports_ingress(other.ports_ingress), recirc_ports_ingress(other.recirc_ports_ingress),
      controller_ingress(other.controller_ingress), dropped_ingress(other.dropped_ingress),
      controller_dropped_ingress(other.controller_dropped_ingress),
      controller_ingress_forwarded_past_gate(other.controller_ingress_forwarded_past_gate) {}

PerfOracle::PerfOracle(PerfOracle &&other)
    : front_panel_ports_capacities(std::move(other.front_panel_ports_capacities)),
      recirculation_ports_capacities(std::move(other.recirculation_ports_capacities)), max_switch_capacity(std::move(other.max_switch_capacity)),
      controller_state_updates_capacity(std::move(other.controller_state_updates_capacity)), avg_pkt_size(std::move(other.avg_pkt_size)),
      profile_pps(other.profile_pps), controller_packet_io_capacity(other.controller_packet_io_capacity),
      controller_table_entry_update_time(other.controller_table_entry_update_time), controller_full_queue_wait(other.controller_full_queue_wait),
      controller_state_updates(other.controller_state_updates), state_updates_at_hand_off(other.state_updates_at_hand_off),
      switch_lookups(std::move(other.switch_lookups)),

      unaccounted_ingress(std::move(other.unaccounted_ingress)), ports_ingress(std::move(other.ports_ingress)),
      recirc_ports_ingress(std::move(other.recirc_ports_ingress)), controller_ingress(std::move(other.controller_ingress)),
      dropped_ingress(std::move(other.dropped_ingress)), controller_dropped_ingress(std::move(other.controller_dropped_ingress)),
      controller_ingress_forwarded_past_gate(std::move(other.controller_ingress_forwarded_past_gate)) {}

PerfOracle &PerfOracle::operator=(const PerfOracle &other) {
  if (this == &other) {
    return *this;
  }

  front_panel_ports_capacities           = other.front_panel_ports_capacities;
  recirculation_ports_capacities         = other.recirculation_ports_capacities;
  max_switch_capacity                    = other.max_switch_capacity;
  controller_state_updates_capacity      = other.controller_state_updates_capacity;
  avg_pkt_size                           = other.avg_pkt_size;
  profile_pps                            = other.profile_pps;
  controller_packet_io_capacity          = other.controller_packet_io_capacity;
  controller_table_entry_update_time     = other.controller_table_entry_update_time;
  controller_full_queue_wait             = other.controller_full_queue_wait;
  controller_state_updates               = other.controller_state_updates;
  state_updates_at_hand_off              = other.state_updates_at_hand_off;
  switch_lookups                         = other.switch_lookups;
  unaccounted_ingress                    = other.unaccounted_ingress;
  ports_ingress                          = other.ports_ingress;
  recirc_ports_ingress                   = other.recirc_ports_ingress;
  controller_ingress                     = other.controller_ingress;
  dropped_ingress                        = other.dropped_ingress;
  controller_dropped_ingress             = other.controller_dropped_ingress;
  controller_ingress_forwarded_past_gate = other.controller_ingress_forwarded_past_gate;

  return *this;
}

void PerfOracle::add_fwd_traffic(u16 port, const port_ingress_t &ingress) {
  if (ingress.get_total_hr() == 0) {
    return;
  }

  assert_or_panic(front_panel_ports_capacities.contains(port), "Unknown port %u", port);

  ports_ingress[port] += ingress;
  unaccounted_ingress = unaccounted_ingress - ingress.get_total_hr();
}

void PerfOracle::add_dropped_traffic(hit_rate_t hr) {
  dropped_ingress     = dropped_ingress + hr;
  unaccounted_ingress = unaccounted_ingress - hr;
}

void PerfOracle::add_controller_dropped_traffic(hit_rate_t hr) {
  add_dropped_traffic(hr);
  controller_dropped_ingress = controller_dropped_ingress + hr;
}

void PerfOracle::add_fwd_traffic(u16 port, hit_rate_t hr) {
  if (hr == 0_hr) {
    return;
  }

  assert(front_panel_ports_capacities.contains(port) && "Invalid port");
  port_ingress_t ingress;
  ingress.global = hr;
  add_fwd_traffic(port, ingress);
}

void PerfOracle::add_controller_traffic(const port_ingress_t &ingress) { controller_ingress += ingress; }

void PerfOracle::add_controller_state_updates(const controller_state_updates_t &updates) {
  if (updates.keys_per_sec_in_profile > 0) {
    controller_state_updates.push_back(updates);
  }
}

void PerfOracle::set_state_updates_at_hand_off(LibBDD::bdd_node_id_t hand_off, const controller_state_updates_t &updates) {
  state_updates_at_hand_off[hand_off] = updates;
}

std::optional<controller_state_updates_t> PerfOracle::get_state_updates_at_hand_off(LibBDD::bdd_node_id_t hand_off) const {
  const auto found = state_updates_at_hand_off.find(hand_off);
  if (found == state_updates_at_hand_off.end()) {
    return std::nullopt;
  }
  return found->second;
}

void PerfOracle::add_switch_lookup(LibBDD::bdd_node_id_t node, addr_t obj, const switch_lookup_tables_t &tables) {
  switch_lookup_t &lookup = switch_lookups[node];
  lookup.objs.insert(obj);
  lookup.tables = tables;
}

bool PerfOracle::has_switch_lookup(addr_t obj) const {
  for (const auto &[node, lookup] : switch_lookups) {
    if (lookup.objs.contains(obj)) {
      return true;
    }
  }
  return false;
}

std::optional<switch_lookup_tables_t> PerfOracle::get_written_tables(const controller_state_updates_t &updates) const {
  switch_lookup_tables_t written{
      .tables          = updates.tables_written_per_key,
      .expiring_tables = updates.tables_expired_per_key,
  };
  if (updates.objs_written_per_key.empty()) {
    return written;
  }
  bool writes_switch = false;
  for (const auto &[node, lookup] : switch_lookups) {
    for (addr_t obj : updates.objs_written_per_key) {
      if (lookup.objs.contains(obj)) {
        writes_switch = true;
        written.tables += lookup.tables.tables;
        written.expiring_tables += lookup.tables.expiring_tables;
        break;
      }
    }
  }
  if (!writes_switch) {
    return std::nullopt;
  }
  return written;
}

void PerfOracle::add_controller_traffic_forwarded_past_gate(hit_rate_t hr) {
  controller_ingress_forwarded_past_gate = controller_ingress_forwarded_past_gate + hr;
}

void PerfOracle::add_controller_traffic(hit_rate_t hr) {
  port_ingress_t ingress;
  ingress.global = hr;
  add_controller_traffic(ingress);
}

void PerfOracle::add_recirculated_traffic(const port_ingress_t &ingress) { recirc_ports_ingress += ingress; }

void PerfOracle::add_recirculated_traffic(hit_rate_t hr) {
  port_ingress_t ingress;
  ingress.global = hr;
  add_recirculated_traffic(ingress);
}

std::vector<double> PerfOracle::get_recirculated_egress(pps_t global_ingress) const {
  // We assume a uniform distribution of traffic throughout pipes.
  // As such, we decompose this into a calculation of recirculation traffic for each pipe, and
  // add them all up at the end.
  // Then, we need to consider the traffic coming from each recirculation depth.
  // For example, if we have an additional recirculation, we will have traffic coming from
  // the first recirculation (depth 0).

  std::optional<u8> max_depth;
  for (auto &[rdepth, hr] : recirc_ports_ingress.recirc) {
    max_depth = std::max(max_depth.value_or(0), static_cast<u8>(rdepth + 1));
  }
  for (const auto &[port, port_ingress] : ports_ingress) {
    for (const auto &[rport_depth, _] : port_ingress.recirc) {
      max_depth = std::max(max_depth.value_or(0), rport_depth);
    }
  }
  for (const auto &[rport_depth, _] : controller_ingress.recirc) {
    max_depth = std::max(max_depth.value_or(0), rport_depth);
  }

  if (!max_depth.has_value()) {
    return {};
  }

  // First element is the Tout component from the first recirculation (i.e.
  // comming directly from global ingress). The rest are the Tout components
  // from the surplus recirculations.
  std::vector<bps_t> Tout(max_depth.value() + 1, 0);

  const bps_t global_ingress_bps = pps2bps(global_ingress, avg_pkt_size);
  const double Tin_bps_per_pipe  = (global_ingress_bps * recirc_ports_ingress.global.value) / recirculation_ports_capacities.size();
  if (Tin_bps_per_pipe == 0) {
    return std::vector<double>(Tout.size(), 0.0);
  }

  assert(std::all_of(recirculation_ports_capacities.begin(), recirculation_ports_capacities.end(),
                     [&](const auto &p) { return p.second == recirculation_ports_capacities.begin()->second; }) &&
         "All recirculation ports must have the same capacity");
  const double Cr = recirculation_ports_capacities.begin()->second;

  hit_rate_t cummulative_recirc_hr = recirc_ports_ingress.global;
  for (auto &[rdepth, hr] : recirc_ports_ingress.recirc) {
    cummulative_recirc_hr = cummulative_recirc_hr + hr;
  }

  // Every pass goes through the port, so its load is Tin * (1 + s0 + s0 * s1 + ...): the sum of
  // the fractions of the global ingress on each pass.
  const double recirc_port_load_bps = (global_ingress_bps * cummulative_recirc_hr.value) / recirculation_ports_capacities.size();

  if (recirc_port_load_bps <= Cr) {
    Tout[0] = global_ingress_bps * recirc_ports_ingress.global.value;
    for (auto &[rdepth, hr] : recirc_ports_ingress.recirc) {
      assert(static_cast<size_t>(rdepth + 1) < Tout.size());
      Tout[rdepth + 1] = global_ingress_bps * hr.value;
    }
    const double bits_per_pkt = pps2bps(1, avg_pkt_size);
    std::vector<double> Tout_pps(Tout.size());
    for (size_t i = 0; i < Tout.size(); i++) {
      Tout_pps[i] = Tout[i] / bits_per_pkt;
    }
    return Tout_pps;
  }

  switch (Tout.size()) {
  case 1: {
    // Single recirculation, easy.
    // Receiving traffic only from global ingress, no surplus.
    Tout[0] = std::min(Tin_bps_per_pipe, Cr);
    // std::cerr << "[Single recirc] Tout[0] = " << tput2str(Tout[0], "bps") << "\n";
  } break;
  case 2: {
    // Recirculation surplus.
    // s is relative to the first recirculation.

    const double s  = recirc_ports_ingress.get_hr_at_recirc_depth(0) / recirc_ports_ingress.global;
    const double Ts = std::min((-Tin_bps_per_pipe + sqrt(Tin_bps_per_pipe * Tin_bps_per_pipe + 4 * Cr * Tin_bps_per_pipe * s)) / 2, Tin_bps_per_pipe);

    Tout[0] = (Tin_bps_per_pipe / (Tin_bps_per_pipe + Ts)) * Cr * (1.0 - s);
    Tout[1] = (Ts / (Tin_bps_per_pipe + Ts)) * Cr;

    // std::cerr << "[Double recirc] s = " << s << "\n";
    // std::cerr << "[Double recirc] Ts = " << tput2str(Ts, "bps") << "\n";
    // std::cerr << "[Double recirc] Tout[0] = " << tput2str(Tout[0], "bps") << "\n";
    // std::cerr << "[Double recirc] Tout[1] = " << tput2str(Tout[1], "bps") << "\n";
  } break;
  default: {
    // n surplus levels. s[0] is the fraction of the first-pass egress that goes around again,
    // and s[i] the fraction of the i-th surplus egress that goes around once more. Each level
    // i feeds the port with Ts[i] and, when saturated, gets its share Ts[i] / (Tin + sum(Ts))
    // of Cr, so Ts[0] is the positive root of
    //   Ts0 * (Tin + Ts0 + Ts1 + ...) = s0 * Tin * Cr,  with  Ts[i] = Ts[i-1] * s[i] * Ts0 / (Tin * s0).
    const size_t n = Tout.size() - 1;

    std::vector<double> s(n, 0.0);
    hit_rate_t prev = recirc_ports_ingress.global;
    for (size_t i = 0; i < n; i++) {
      const hit_rate_t hr = recirc_ports_ingress.get_hr_at_recirc_depth(i);
      s[i]                = prev > 0 ? hr / prev : 0.0;
      prev                = hr;
    }

    if (s[0] <= 0) {
      // No surplus after all: only the first pass goes through the port.
      Tout[0] = std::min(Tin_bps_per_pipe, Cr);
      break;
    }

    // Polynomial in Ts0, by increasing degree: -s0*Tin*Cr + Tin*x + x^2 + sum_i c_i * x^(i+2),
    // c_i = prod_{j=1..i} s[j] / (Tin * s0)^i.
    std::vector<double> Ts0_coefficients = {-1.0 * Tin_bps_per_pipe * Cr * s[0], Tin_bps_per_pipe, 1.0};
    for (size_t i = 1; i < n; i++) {
      double coefficient = 1.0;
      for (size_t j = 1; j <= i; j++) {
        coefficient *= s[j];
      }
      coefficient /= pow(Tin_bps_per_pipe * s[0], static_cast<double>(i));
      Ts0_coefficients.push_back(coefficient);
    }

    std::vector<double> Ts(n, 0.0);
    Ts[0] = newton_root_finder(Ts0_coefficients, 0, Cr);
    for (size_t i = 1; i < n; i++) {
      Ts[i] = pow(Ts[0], static_cast<double>(i + 1)) / pow(Tin_bps_per_pipe * s[0], static_cast<double>(i));
      for (size_t j = 1; j <= i; j++) {
        Ts[i] *= s[j];
      }
    }

    double Ts_sum = 0;
    for (size_t i = 0; i < n; i++) {
      Ts_sum += Ts[i];
    }

    const double share = Cr / (Tin_bps_per_pipe + Ts_sum);
    Tout[0]            = Tin_bps_per_pipe * share * (1.0 - s[0]);
    for (size_t i = 1; i < n; i++) {
      Tout[i] = Ts[i - 1] * share * (1.0 - s[i]);
    }
    Tout[n] = Ts[n - 1] * share;
  }
  }

  // In packets, kept fractional: the stable-throughput search below tolerates a few hundred pps
  // of loss, and a plan bound by the controller loses about one pps per million of ingress, so
  // every pps truncated here would move its estimate by ~1 Mpps.
  const double bits_per_pkt = pps2bps(1, avg_pkt_size);
  std::vector<double> Tout_pps(Tout.size());
  for (size_t i = 0; i < Tout.size(); i++) {
    Tout_pps[i] = Tout[i] / bits_per_pkt * recirculation_ports_capacities.size();
  }

  return Tout_pps;
}

bps_t PerfOracle::get_max_input_bps() const {
  bps_t Tin_max = 0;
  for (auto [_, capacity] : front_panel_ports_capacities)
    Tin_max += capacity;
  return Tin_max;
}

pps_t PerfOracle::get_max_input_pps() const { return bps2pps(get_max_input_bps(), avg_pkt_size); }

double PerfOracle::estimate_tput_exact(pps_t ingress) const {
  // 1. First we calculate the recirculation egress for each recirculation depth.
  // Recirculation traffic can only come from global ingress and other recirculation ports.
  const std::vector<double> recirc_egress = get_recirculated_egress(ingress);

  // The traffic leaving the recirculation ports at depth d (its (d+1)-th pass) is shared by
  // its consumers in proportion to their fraction of everything on that pass: the first-pass
  // fraction for depth 0, the surplus fraction of the previous depth after that.
  const auto pass_hr = [this](recirculation_depth_t depth) -> hit_rate_t {
    return depth == 0 ? recirc_ports_ingress.global : recirc_ports_ingress.get_hr_at_recirc_depth(depth - 1);
  };

  // The traffic a consumer takes out of a recirculation pass: its fraction of everything on that
  // pass. A pass nothing goes through (a zero-traffic branch that was recirculated) carries none.
  const auto share_of_pass = [&](recirculation_depth_t depth, hit_rate_t hr) -> double {
    const hit_rate_t pass = pass_hr(depth);
    return pass > 0 ? recirc_egress.at(depth) * (hr / pass) : 0.0;
  };

  // 2. Then we calculate the controller throughput (as it can be a bottleneck).
  // The controller can receive traffic from both global ingress and recirculation ports.
  double controller_tput = ingress * controller_ingress.global.value;
  for (const auto &[recirc_depth, hr] : controller_ingress.recirc) {
    controller_tput += share_of_pass(recirc_depth, hr);
  }

  // The controller's packets are the first ones of new flows: their rate follows the workload's
  // churn, carried by the profile's own timeline, not the packet rate. Past its capacity it serves
  // only that many, and the rest are lost, unless a punt gate forwards them.
  const hit_rate_t total_controller_hr  = controller_ingress.get_total_hr();
  const double controller_punts_per_sec = total_controller_hr.value * profile_pps;
  if (controller_punts_per_sec > controller_state_updates_capacity && total_controller_hr > 0) {
    const double served  = controller_state_updates_capacity / controller_punts_per_sec;
    const double waiting = (total_controller_hr - controller_ingress_forwarded_past_gate).value / total_controller_hr.value;
    controller_tput *= 1 - waiting * (1 - served);
  }

  // Keys waiting on a controller write keep being handed off. Every expiry period the controller stops to
  // age out the keys that left, a write each: the hand-offs queue meanwhile. Past a stall the path
  // to the controller drains no longer, every hand-off waits behind a full queue, and the packets
  // of the keys waiting meanwhile are lost.
  double flooded_loss = 0;
  if (!controller_state_updates.empty() && profile_pps > 0) {
    double stall        = 0;
    double handed_off   = 0;
    double waiting      = 0;
    double writing_time = 0;
    for (const controller_state_updates_t &updates : controller_state_updates) {
      const std::optional<switch_lookup_tables_t> tables = get_written_tables(updates);
      if (!tables) {
        continue;
      }
      const double keys_per_sec = updates.keys_per_sec_in_profile;
      const double key_pps      = updates.key_pps_in_profile * ingress / profile_pps;
      const double hand_offs    = updates.max_key_pps_to_controller ? std::min(key_pps, *updates.max_key_pps_to_controller) : key_pps;
      stall += keys_per_sec * updates.key_idle_timeout_sec * tables->expiring_tables * controller_table_entry_update_time / 1e9;
      if (updates.max_key_pps_to_controller) {
        writing_time += keys_per_sec * (tables->tables + tables->expiring_tables) * controller_table_entry_update_time / 1e9;
      }
      handed_off += keys_per_sec * hand_offs;
      if (updates.waiting_packets_lost) {
        waiting += keys_per_sec * key_pps * controller_full_queue_wait / 1e9;
      }
    }
    // The controller drains the path only while it isn't writing. Only caches' installs count: their
    // tables are known before they're placed, so speculation sees the same cost placement does.
    const double capacity = controller_packet_io_capacity * std::max(0.0, 1 - writing_time);
    // A stall builds a queue that the path drains while new keys keep adding to it: it never drains
    // once the stall outlasts sqrt(2) times the path's capacity over the rate keys are handed off.
    // Without any stall, waiting keys' hand-offs during their installs alone may outgrow the path.
    const bool outgrown = handed_off * controller_table_entry_update_time / 1e9 > capacity;
    if (handed_off > 0 && (outgrown || stall > std::sqrt(2.0) * capacity / handed_off)) {
      flooded_loss = waiting;
    }
  }

  // 3. Finally we calculate the egress throughput for each front-panel port.
  double tput = 0;

  hit_rate_t unaccounted_controller_hr = total_controller_hr - controller_dropped_ingress;

  for (const auto &[fwd_port, port_ingress] : ports_ingress) {
    double port_tput = ingress * port_ingress.global.value;

    if (total_controller_hr > 0) {
      const double rel_ctrl_hr = port_ingress.controller / total_controller_hr;
      port_tput += controller_tput * rel_ctrl_hr;
      unaccounted_controller_hr = unaccounted_controller_hr - port_ingress.controller;
    }

    for (const auto &[recirc_depth, hr] : port_ingress.recirc) {
      port_tput += share_of_pass(recirc_depth, hr);
    }

    const double port_capacity = front_panel_ports_capacities.at(fwd_port) / static_cast<double>(pps2bps(1, avg_pkt_size));

    tput += std::min(port_tput, port_capacity);
  }

  // There's controller traffic which has not yet been forwarded to any front-panel port.
  // Let's optimistically steer it to a mock port and count it as throughput.
  if (unaccounted_controller_hr > 0) {
    const double rel_ctrl_hr = unaccounted_controller_hr / total_controller_hr;
    tput += controller_tput * rel_ctrl_hr;
  }

  const hit_rate_t remaining_hr = unaccounted_ingress - unaccounted_controller_hr;
  tput += ingress * remaining_hr.value;
  tput -= flooded_loss;
  tput = std::max(tput, 0.0);

  // We shouldn't need this here, but sometimes it happens...
  // We should investigate why.
  tput = std::min(tput, static_cast<double>(ingress));

  // And finally considering the switch bottleneck.
  tput = std::min(tput, static_cast<double>(max_switch_capacity));

  assert_or_panic(std::isfinite(tput), "Throughput estimate is not finite");

  // std::cerr << "Estimated throughput: " << tput2str(tput, "pps") << "\n";
  // std::cerr << "Estimated throughput (bps): " << tput2str(pps2bps(tput, avg_pkt_size), "bps") << "\n";

  return tput;
}

pps_t PerfOracle::estimate_tput(pps_t ingress) const { return static_cast<pps_t>(std::llround(estimate_tput_exact(ingress))); }

void PerfOracle::assert_final_state() const {
  hit_rate_t egress_hr = 0_hr;
  for (const auto &[fwd_port, port_ingress] : ports_ingress) {
    egress_hr = egress_hr + port_ingress.get_total_hr();
  }

  hit_rate_t unaccounted_controller_hr = controller_ingress.get_total_hr() - controller_dropped_ingress;
  for (const auto &[fwd_port, port_ingress] : ports_ingress) {
    unaccounted_controller_hr = unaccounted_controller_hr - port_ingress.controller;
  }

  const hit_rate_t accounted_hr = egress_hr + dropped_ingress;

  const bool perf_oracle_correct_final_state = (unaccounted_ingress == 0) && (unaccounted_controller_hr == 0) && (accounted_hr == 1);

  if (!perf_oracle_correct_final_state) {
    panic("Invalid perf oracle final state\n"
          "  unaccounted_ingress: %s\n"
          "  unaccounted_controller_hr: %s\n"
          "  egress_hr (%s) + dropped_ingress (%s) == %s",
          unaccounted_ingress.to_string().c_str(), unaccounted_controller_hr.to_string().c_str(), egress_hr.to_string().c_str(),
          dropped_ingress.to_string().c_str(), accounted_hr.to_string().c_str());
  }
}

std::ostream &operator<<(std::ostream &os, const port_ingress_t &ingress) {
  os << "(";
  os << std::fixed << std::setprecision(6);
  os << "global=" << ingress.global;
  os << ",ctrl=" << ingress.controller;
  os << ",recirc=[";
  for (const auto &[recirc_depth, hr] : ingress.recirc) {
    os << "(";
    os << "depth=" << static_cast<int>(recirc_depth);
    os << ",hr=" << hr;
    os << ")";
  }
  os << "])";
  return os;
}

void PerfOracle::debug() const {
  std::vector<u16> ports;
  for (const auto &[port, _] : ports_ingress) {
    ports.push_back(port);
  }
  std::sort(ports.begin(), ports.end());

  std::cerr << "======================= PerfOracle =======================\n";
  std::cerr << "Ports:\n";
  for (u16 port : ports) {
    const port_ingress_t &ingress = ports_ingress.at(port);
    std::cerr << "  ";
    std::cerr << std::setw(3) << std::right << port;
    std::cerr << ": ";
    std::cerr << ingress;
    std::cerr << "\n";
  }
  std::cerr << "Dropped ingress: " << dropped_ingress << "\n";
  std::cerr << "Unaccounted ingress: " << unaccounted_ingress << "\n";
  std::cerr << "Controller: " << controller_ingress << "\n";
  std::cerr << "Recirculation ports: " << recirc_ports_ingress << "\n";
  std::cerr << "==========================================================\n";
}

// The loss a plan may sustain and still count as lossless.
constexpr const pps_t STABLE_TPUT_PRECISION{500};
// How finely the bisection pins the largest such ingress. Finer than the tolerance on purpose:
// the score ranks throughputs at three significant digits, and plans whose models differ only
// in floating-point noise must land on the same figure, not up to a tolerance apart.
constexpr const pps_t STABLE_TPUT_SEARCH_PRECISION{1};

pps_t PerfOracle::find_stable_tput(pps_t ingress) const {
  double egress = 0;
  // The egress at the largest ingress found stable: the last probe may lie past it, where a loss
  // that sets in at once (a flooded controller) leaves far less.
  double stable_egress = 0;

  ingress = estimate_tput(ingress);

  pps_t prev_ingress = ingress;
  pps_t precision    = STABLE_TPUT_SEARCH_PRECISION + 1;
  double delta       = ingress;
  pps_t floor        = 0;
  pps_t ceil         = ingress;

  // Algorithm for converging to a stable throughput (basically a binary search).
  // Hopefully this won't take many iterations...
  while (precision > STABLE_TPUT_SEARCH_PRECISION) {
    const double egress_estimation = estimate_tput_exact(ingress);
    const double unavoidable_drop  = ingress * get_dropped_ingress().value;

    prev_ingress = ingress;
    egress       = std::min(static_cast<double>(ingress), egress_estimation + unavoidable_drop);
    delta        = ingress - egress;

    if (delta <= STABLE_TPUT_PRECISION) {
      floor         = ingress;
      stable_egress = egress;
    } else {
      ceil = ingress;
    }

    ingress   = (floor + ceil) / 2;
    precision = ingress > prev_ingress ? ingress - prev_ingress : prev_ingress - ingress;
  }

  return static_cast<pps_t>(std::llround(stable_egress));
}

} // namespace LibSynapse