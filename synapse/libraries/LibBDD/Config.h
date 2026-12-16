#pragma once

#include <LibCore/Types.h>

#include <optional>
#include <unordered_set>

namespace LibBDD {

class BDD;
class Call;

std::optional<addr_t> get_obj_from_call(const Call *call);

struct dchain_config_t {
  u64 index_range;
};

struct map_config_t {
  u64 capacity;
  bits_t key_size;
};

struct vector_periodic_clear_t {
  time_ns_t interval;
  size_t position_in_clearing_order;
};

struct vector_config_t {
  u64 capacity;
  bits_t elem_size;
};

struct cms_config_t {
  u64 height;
  u64 width;
  bits_t key_size;
  time_ns_t cleanup_interval;
};

// The CRC-32 a crc32_hasher was initialized with (the rocksoft parameters of crc32_config).
struct crc32_hasher_config_t {
  u32 polynomial;
  bool reversed;
  u32 init;
  u32 xor_out;
};

struct bf_config_t {
  u64 height;
  u64 width;
  bits_t key_size;
  time_ns_t cleanup_interval;
};

struct cht_config_t {
  u64 capacity;
  u64 height;
};

struct lpm_config_t {
  u64 capacity;
  bits_t key_size;
};

struct cache_config_t {
  u64 capacity;
  bits_t key_size;
};

struct decision_tree_config_t {
  u64 capacity;
  std::vector<u32> max_bins;
  std::optional<u64> nodes;
  std::optional<std::vector<std::vector<u32>>> thresholds; // per feature, ascending
  std::optional<i32> min_value;
  std::optional<i32> max_value;
};

struct tb_config_t {
  u64 capacity;
  Bps_t rate;
  bytes_t burst;
  bits_t key_size;
};

dchain_config_t get_dchain_config_from_bdd(const BDD &bdd, addr_t dchain_addr);
map_config_t get_map_config_from_bdd(const BDD &bdd, addr_t map_addr);
vector_config_t get_vector_config_from_bdd(const BDD &bdd, addr_t vector_addr);
cms_config_t get_cms_config_from_bdd(const BDD &bdd, addr_t cms_addr);
crc32_hasher_config_t get_crc32_hasher_config_from_bdd(const BDD &bdd, addr_t hasher_addr);
std::optional<vector_periodic_clear_t> get_vector_periodic_clear_from_bdd(const BDD &bdd, addr_t vector_addr);
bf_config_t get_bf_config_from_bdd(const BDD &bdd, addr_t bf_addr);
cht_config_t get_cht_config_from_bdd(const BDD &bdd, addr_t cht_addr);
tb_config_t get_tb_config_from_bdd(const BDD &bdd, addr_t tb_addr);
lpm_config_t get_lpm_config_from_bdd(const BDD &bdd, addr_t lpm_addr);
cache_config_t get_cache_config_from_bdd(const BDD &bdd, addr_t cache_addr);
decision_tree_config_t get_decision_tree_config_from_bdd(const BDD &bdd, addr_t tree_addr);

struct map_coalescing_objs_t {
  addr_t map;
  addr_t dchain;
  std::unordered_set<addr_t> vectors;
};

} // namespace LibBDD