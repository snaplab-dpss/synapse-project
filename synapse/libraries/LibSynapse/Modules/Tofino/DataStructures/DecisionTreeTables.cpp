#include <LibSynapse/Modules/Tofino/DataStructures/DecisionTreeTables.h>
#include <LibCore/Debug.h>

#include <algorithm>
#include <iterator>
#include <iostream>
#include <unordered_map>

namespace LibSynapse {
namespace Tofino {

namespace {

// One bit per threshold, in whole bytes: the controller writes codes as byte strings.
bits_t code_bits_for(u32 bins) {
  assert(bins > 0 && "A feature has at least one bin");
  const bits_t thresholds = bins - 1;
  return ((thresholds + 7) / 8) * 8;
}

// The entries of a feature's table for any thresholds the bins allow. A bin is a range of values,
// matched as the prefixes that cover it; each threshold can split one prefix into as many as the
// value has bits. Never more than there are values.
u32 feature_table_capacity(u32 bins, bits_t value_bits) {
  const u64 thresholds = bins - 1;
  const u64 prefixes   = thresholds * value_bits + 1;
  const u64 values     = value_bits >= 32 ? (1ull << 32) : (1ull << value_bits);
  return static_cast<u32>(std::min(prefixes, values));
}

// The entries of a feature's table for these thresholds: the fewest prefixes of the values, the
// longest matching one winning, that give each value its bin, with bin 0 left to the table's
// default action. ORTC (Draves et al., "Constructing Optimal IP Routing Tables", INFOCOM 1999)
// over the binary trie of the values, split only where a threshold falls inside a node.
//
// DUPLICATED from libsycon (include/sycon/data_structures/decision_tree_tables.h,
// DecisionTreeTables::feature_entries), which installs these entries: the table is sized for what
// the controller installs, so a change there must be made here too.
u32 feature_table_entries(const std::vector<u32> &thresholds, bits_t value_bits) {
  struct node_t {
    std::vector<u32> bins; // the bins the node can give without an entry of its own costing more
    int children[2];
  };
  std::vector<node_t> nodes;

  const auto bin_of = [&thresholds](u64 value) {
    return static_cast<u32>(
        std::lower_bound(thresholds.begin(), thresholds.end(), value, [](u32 threshold, u64 v) { return static_cast<u64>(threshold) < v; }) -
        thresholds.begin());
  };

  // Bottom up: a node inside one bin gives that bin; above, the bins both halves can give, or, if
  // there are none, those either can.
  const auto build = [&](const auto &self, u64 first, bits_t free_bits) -> int {
    const int id = static_cast<int>(nodes.size());
    nodes.push_back({{}, {-1, -1}});
    const u32 first_bin = bin_of(first);
    if (first_bin == bin_of(first + (1ull << free_bits) - 1)) {
      nodes[id].bins = {first_bin};
      return id;
    }
    const int left  = self(self, first, free_bits - 1);
    const int right = self(self, first + (1ull << (free_bits - 1)), free_bits - 1);
    std::vector<u32> bins;
    std::set_intersection(nodes[left].bins.begin(), nodes[left].bins.end(), nodes[right].bins.begin(), nodes[right].bins.end(),
                          std::back_inserter(bins));
    if (bins.empty()) {
      std::set_union(nodes[left].bins.begin(), nodes[left].bins.end(), nodes[right].bins.begin(), nodes[right].bins.end(), std::back_inserter(bins));
    }
    nodes[id].bins        = std::move(bins);
    nodes[id].children[0] = left;
    nodes[id].children[1] = right;
    return id;
  };

  // Top down: a node takes the bin the prefix above it gives when it can, and an entry otherwise.
  u32 entries       = 0;
  const auto assign = [&](const auto &self, int id, u32 inherited) -> void {
    const node_t &node = nodes[id];
    u32 bin            = inherited;
    if (!std::binary_search(node.bins.begin(), node.bins.end(), inherited)) {
      bin = node.bins.front();
      entries++;
    }
    if (node.children[0] >= 0) {
      self(self, node.children[0], bin);
      self(self, node.children[1], bin);
    }
  };

  const int root = build(build, 0, value_bits);
  assign(assign, root, 0);
  return entries;
}

struct thresholds_hash_t {
  size_t operator()(const std::vector<u32> &thresholds) const {
    size_t hash = thresholds.size();
    for (u32 threshold : thresholds) {
      hash ^= std::hash<u32>{}(threshold) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
    }
    return hash;
  }
};

// The tables are rebuilt at every speculated placement, from the same few trees.
u32 memoized_feature_table_entries(const std::vector<u32> &thresholds, bits_t value_bits) {
  static std::unordered_map<bits_t, std::unordered_map<std::vector<u32>, u32, thresholds_hash_t>> memo;
  std::unordered_map<std::vector<u32>, u32, thresholds_hash_t> &by_thresholds = memo[value_bits];
  auto it                                                                     = by_thresholds.find(thresholds);
  if (it == by_thresholds.end()) {
    it = by_thresholds.emplace(thresholds, feature_table_entries(thresholds, value_bits)).first;
  }
  return it->second;
}

// The widest code any of the trees needs for feature `i`.
bits_t code_bits_of(const std::vector<DecisionTreeTables::tree_t> &trees, size_t i) {
  bits_t bits = 0;
  for (const DecisionTreeTables::tree_t &tree : trees) {
    bits = std::max(bits, code_bits_for(tree.max_bins.at(i)));
  }
  return bits;
}

std::vector<DecisionTreeTables::feature_t> build_features(const DS_ID &id, const std::vector<DecisionTreeTables::tree_t> &trees,
                                                          const std::vector<bits_t> &value_bits) {
  assert(!trees.empty() && "At least one tree");

  std::vector<DecisionTreeTables::feature_t> features;
  for (size_t i = 0; i < value_bits.size(); i++) {
    DecisionTreeTables::feature_t feature;
    feature.value_bits = std::clamp<bits_t>(((value_bits[i] + 7) / 8) * 8, 8, DecisionTreeTables::FEATURE_BITS);
    feature.code_bits  = code_bits_of(trees, i);
    if (feature.code_bits > 0) {
      u32 capacity = 0;
      for (const DecisionTreeTables::tree_t &tree : trees) {
        if (tree.thresholds) {
          capacity += memoized_feature_table_entries(tree.thresholds->at(i), feature.value_bits);
        } else if (tree.max_bins[i] > 1) {
          capacity += feature_table_capacity(tree.max_bins[i], feature.value_bits);
        }
      }
      // A table holds at least one entry, even if no tree loaded tests the feature.
      capacity             = std::max<u32>(capacity, 1);
      const DS_ID table_id = id + "_feature_" + std::to_string(i);
      feature.table.emplace(table_id, capacity, std::vector<bits_t>{DecisionTreeTables::TREE_BITS, feature.value_bits}, false);
    }
    features.push_back(feature);
  }
  return features;
}

LPM build_tree_table(const DS_ID &id, const std::vector<DecisionTreeTables::tree_t> &trees) {
  std::vector<bits_t> keys{DecisionTreeTables::TREE_BITS};
  for (size_t i = 0; i < trees.front().max_bins.size(); i++) {
    if (code_bits_of(trees, i) > 0) {
      keys.push_back(code_bits_of(trees, i));
    }
  }
  // A binary tree of n nodes has (n + 1) / 2 leaves.
  u32 leaves = 0;
  for (const DecisionTreeTables::tree_t &tree : trees) {
    leaves += (tree.nodes.value_or(tree.capacity) + 1) / 2;
  }
  return LPM(id + "_tree", leaves, keys, false);
}

} // namespace

bits_t DecisionTreeTables::key_bits(const std::vector<tree_t> &trees) {
  bits_t total = TREE_BITS;
  for (size_t i = 0; i < trees.front().max_bins.size(); i++) {
    total += code_bits_of(trees, i);
  }
  return total;
}

DecisionTreeTables::DecisionTreeTables(DS_ID _id, const std::vector<tree_t> &_trees, const std::vector<bits_t> &value_bits)
    : DS(DSType::DecisionTreeTables, false, _id), trees(_trees), features(build_features(_id, _trees, value_bits)),
      tree_table(build_tree_table(_id, _trees)) {
  assert(trees.size() <= (1u << TREE_BITS) && "More trees than tree numbers");
  assert(std::all_of(trees.begin(), trees.end(),
                     [this](const tree_t &tree) { return tree.capacity > 0 && tree.max_bins.size() == trees.front().max_bins.size(); }) &&
         "Trees with nodes and the same features");
  assert(key_bits(trees) > TREE_BITS && "Trees that test no feature need no tables");
  assert(key_bits(trees) <= MAX_CODES_BITS && "The codes do not fit a ternary key");
}

DecisionTreeTables::DecisionTreeTables(const DecisionTreeTables &other)
    : DS(other.type, other.primitive, other.id), trees(other.trees), features(other.features), tree_table(other.tree_table) {}

u32 DecisionTreeTables::tree_index(addr_t obj) const {
  for (size_t i = 0; i < trees.size(); i++) {
    if (trees[i].obj == obj) {
      return static_cast<u32>(i);
    }
  }
  panic("Decision tree %lu is not in %s", obj, id.c_str());
}

DS *DecisionTreeTables::clone() const { return new DecisionTreeTables(*this); }

void DecisionTreeTables::debug() const {
  std::cerr << "\n";
  std::cerr << "==== DECISION TREE TABLES ====\n";
  std::cerr << "ID:    " << id << "\n";
  std::cerr << "Trees: " << trees.size() << "\n";
  for (const feature_t &feature : features) {
    if (feature.table) {
      feature.table->debug();
    }
  }
  tree_table.debug();
  std::cerr << "==============================\n";
}

// The codes first, all at once; then the table that matches them.
std::vector<std::unordered_set<const DS *>> DecisionTreeTables::get_internal() const {
  std::vector<std::unordered_set<const DS *>> internal_ds;

  internal_ds.emplace_back();
  for (const feature_t &feature : features) {
    if (feature.table) {
      internal_ds.back().insert(&*feature.table);
    }
  }

  internal_ds.emplace_back();
  internal_ds.back().insert(&tree_table);

  return internal_ds;
}

} // namespace Tofino
} // namespace LibSynapse
