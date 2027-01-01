#pragma once

#include <LibSynapse/Modules/Tofino/DataStructures/DataStructure.h>
#include <LibSynapse/Modules/Tofino/DataStructures/Hash.h>
#include <LibSynapse/Modules/Tofino/DataStructures/Register.h>
#include <LibCore/Types.h>

#include <vector>
#include <optional>
#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

struct BloomFilter : public DS {
  u32 width;
  u32 height;
  bits_t hash_size;

  std::vector<Hash> hashes;
  std::vector<Register> rows;

  BloomFilter(const tna_properties_t &properties, DS_ID id, const std::vector<bits_t> &keys, u32 width, u32 height);

  BloomFilter(const BloomFilter &other);

  DS *clone() const override;
  void debug() const override;
  std::vector<std::unordered_set<const DS *>> get_internal() const override;
};

inline DS_ID build_bloom_filter_reduce_step_id(const DS_ID &bf, u64 query) { return bf + "_all_rows_hit_" + std::to_string(query); }

} // namespace Tofino
} // namespace LibSynapse