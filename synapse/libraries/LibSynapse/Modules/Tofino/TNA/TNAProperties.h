#pragma once

#include <vector>

#include <LibCore/Types.h>

namespace LibSynapse {
namespace Tofino {

struct tna_properties_t {
  int total_ports;
  int total_recirc_ports;
  bytes_t max_phv_bytes_in_condition;
  int pipes;
  int stages;
  bits_t sram_per_stage;
  bits_t tcam_per_stage;
  bits_t map_ram_per_stage;
  int max_logical_tcam_tables_per_stage;
  int max_logical_sram_and_tcam_tables_per_stage;
  int hash_dist_units_per_stage;
  int phv_normal_containers_per_group;
  int phv_mocha_containers_per_group;
  int phv_dark_containers_per_group;
  bits_t phv_size;
  int phv_8bit_containers;
  int phv_16bit_containers;
  int phv_32bit_containers;
  bits_t packet_buffer_size;
  bits_t exact_match_xbar_per_stage;
  int max_exact_match_keys;
  bits_t ternary_match_xbar;
  int max_ternary_match_keys;
  bits_t max_salu_size;
  bits_t max_register_sram;
  int stateful_alus_per_stage;
  int max_register_action_outputs;
  bool long_branches;
  u8 max_digests;
  time_ms_t min_expiration_time;
  pps_t max_capacity;
};

struct tofino_port_t {
  u16 nf_device;
  u16 front_panel_port;
  u16 pipe;
  bps_t capacity;
};

struct tofino_recirculation_port_t {
  u16 dev_port;
  u16 pipe;
  bps_t capacity;
};

struct tna_config_t {
  tna_properties_t properties;
  std::vector<tofino_port_t> ports;
  std::vector<tofino_recirculation_port_t> recirculation_ports;

  std::unordered_set<u16> get_available_devs() const {
    std::unordered_set<u16> available_devs;
    for (const auto &port : ports) {
      available_devs.insert(port.nf_device);
    }
    return available_devs;
  }
};

} // namespace Tofino
} // namespace LibSynapse
