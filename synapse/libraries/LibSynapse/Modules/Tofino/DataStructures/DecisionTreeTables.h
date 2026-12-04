#pragma once

#include <LibSynapse/Modules/Tofino/DataStructures/DataStructure.h>
#include <LibSynapse/Modules/Tofino/DataStructures/LPM.h>
#include <LibCore/Types.h>

#include <optional>
#include <vector>

namespace LibSynapse {
namespace Tofino {

// Decision trees as ternary tables the controller fills: per feature, value -> code (one bit per
// threshold, prefixes minimized with ORTC: Draves et al., "Constructing Optimal IP Routing Tables",
// INFOCOM 1999); then codes -> leaf value, one entry per leaf. Every key starts with the tree's
// number, so several trees share the tables.
struct DecisionTreeTables : public DS {
  // bf-p4c's ternary key limit; the tree table's key is all the codes side by side.
  static constexpr const bits_t MAX_CODES_BITS = 524;
  static constexpr const bits_t FEATURE_BITS   = 32; // what the NF passes for each feature
  static constexpr const bits_t VALUE_BITS     = 32;
  static constexpr const bits_t TREE_BITS      = 8; // the number of the tree, ahead of every key

  struct tree_t {
    addr_t obj;
    u32 capacity; // nodes
    std::vector<u32> max_bins;
    // Known when the NF loads the tree from a file at init.
    std::optional<u32> nodes;
    std::optional<std::vector<std::vector<u32>>> thresholds;
  };

  struct feature_t {
    bits_t value_bits;        // the table's key after the tree: the feature's value, in as many whole bytes as it takes
    bits_t code_bits;         // 0: no table
    std::optional<LPM> table; // (tree, feature) -> code
  };

  std::vector<tree_t> trees;
  std::vector<feature_t> features;
  LPM tree_table;

  DecisionTreeTables(DS_ID id, const std::vector<tree_t> &trees, const std::vector<bits_t> &value_bits);
  DecisionTreeTables(const DecisionTreeTables &other);

  DS *clone() const override;
  void debug() const override;
  std::vector<std::unordered_set<const DS *>> get_internal() const override;

  u32 tree_index(addr_t obj) const;

  static bits_t key_bits(const std::vector<tree_t> &trees);
};

} // namespace Tofino
} // namespace LibSynapse
