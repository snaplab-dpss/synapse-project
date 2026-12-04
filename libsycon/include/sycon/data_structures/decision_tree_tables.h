#pragma once

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "synapse_ds.h"
#include "../args.h"
#include "../libnf.h"
#include "../log.h"
#include "../primitives/table.h"

namespace sycon {

// libnf decision trees, loaded from the NF's files, as match tables: per feature, value -> code
// (bit k set: above threshold k); then codes -> leaf value, one entry per leaf. Keys start with the
// tree's number, so several trees share the tables.
class DecisionTreeTables : public SynapseDS {
private:
  constexpr static bytes_t FEATURE_SIZE{4}; // what the NF passes for each feature
  constexpr static bytes_t VALUE_SIZE{4};
  constexpr static bytes_t TREE_SIZE{1}; // the number of the tree, ahead of every key

  struct feature_t {
    std::optional<Table> table;
    bytes_t value_size; // the table's key after the tree: as many bytes as the feature's value takes
    bytes_t code_size;
    size_t entries; // installed, over all the trees
  };

  struct tree_t {
    libnf::DecisionTree *tree;
    std::vector<std::vector<u32>> thresholds; // per feature: distinct, ascending
  };

  // [first, last]
  struct bins_t {
    u32 first;
    u32 last;
  };

  struct feature_entry_t {
    u64 value;
    bits_t prefix_bits;
    u32 bin;
  };

  std::vector<tree_t> trees;
  std::vector<feature_t> features;
  Table tree_table;

public:
  struct tree_config_t {
    u32 capacity;
    std::vector<u32> max_bins;
  };

  // An empty name: the feature has no table.
  DecisionTreeTables(const std::string &_name, const std::vector<std::string> &feature_table_names, const std::string &tree_table_name,
                     const std::vector<tree_config_t> &tree_configs)
      : SynapseDS(_name), tree_table(tree_table_name) {
    for (const tree_config_t &config : tree_configs) {
      assert(feature_table_names.size() == config.max_bins.size() && "One table name and one bin count per feature");
      tree_t tree;
      tree.tree = nullptr;
      tree.thresholds.resize(config.max_bins.size());
      if (!libnf::decision_tree_allocate(config.capacity, config.max_bins.size(), config.max_bins.data(), &tree.tree)) {
        ERROR("[%s] Unable to allocate decision tree %lu", name.c_str(), trees.size());
      }
      trees.push_back(std::move(tree));
    }

    for (const std::string &table_name : feature_table_names) {
      feature_t feature;
      feature.value_size = 0;
      feature.code_size  = 0;
      feature.entries    = 0;
      if (!table_name.empty()) {
        feature.table.emplace(table_name);
        feature.value_size                         = feature.table->get_ternary_key_size() / 8 - TREE_SIZE;
        const std::vector<table_action_t> &actions = feature.table->get_actions();
        assert(actions.size() == 1 && actions[0].data_fields.size() == 1 && "A feature table has one action, which sets the code");
        feature.code_size = actions[0].data_fields[0].size / 8;
      }
      features.push_back(std::move(feature));
    }
  }

  // `fname` is relative to --nf-dir, where the NF runs from.
  void from_file(u8 index, const std::string &fname) {
    const std::string path = nf_file(fname);
    tree_t &tree           = trees.at(index);

    if (!libnf::decision_tree_from_file(tree.tree, path.c_str())) {
      ERROR("[%s] Unable to load decision tree %u from %s", name.c_str(), index, path.c_str());
    }

    collect_thresholds(tree);
    for (size_t i = 0; i < features.size(); i++) {
      fill_feature_table(index, features[i], tree.thresholds[i]);
    }

    std::vector<bins_t> bins;
    for (const std::vector<u32> &thresholds : tree.thresholds) {
      bins.push_back({0, static_cast<u32>(thresholds.size())});
    }
    fill_tree_table(index, 0, bins);

    LOG_DEBUG("[%s] Loaded %s as tree %u (%u nodes)", name.c_str(), path.c_str(), index, libnf::decision_tree_num_nodes(tree.tree));
  }

  int predict(u8 index, const buffer_t &feature_values) const {
    assert(feature_values.size == features.size() * FEATURE_SIZE && "One value per feature");
    return libnf::decision_tree_predict(trees.at(index).tree, reinterpret_cast<const u32 *>(feature_values.data));
  }

private:
  void collect_thresholds(tree_t &tree) {
    for (u32 node = 0; node < libnf::decision_tree_num_nodes(tree.tree); node++) {
      u32 feature, threshold, left, right;
      if (libnf::decision_tree_get_split(tree.tree, node, &feature, &threshold, &left, &right)) {
        tree.thresholds[feature].push_back(threshold);
      }
    }
    for (size_t i = 0; i < features.size(); i++) {
      std::vector<u32> &thresholds = tree.thresholds[i];
      std::sort(thresholds.begin(), thresholds.end());
      thresholds.erase(std::unique(thresholds.begin(), thresholds.end()), thresholds.end());
      assert((features[i].table.has_value() || thresholds.empty()) && "A feature without a table cannot be tested");
      assert(thresholds.size() <= features[i].code_size * 8 && "More thresholds than code bits");
    }
  }

  static void prepend_tree(u8 index, const buffer_t &key, const buffer_t &mask, buffer_t &tree_key, buffer_t &tree_mask) {
    tree_key     = buffer_t(TREE_SIZE + key.size);
    tree_mask    = buffer_t(TREE_SIZE + mask.size);
    tree_key[0]  = index;
    tree_mask[0] = 0xff;
    for (bytes_t i = 0; i < key.size; i++) {
      tree_key[TREE_SIZE + i]  = key.get(i);
      tree_mask[TREE_SIZE + i] = mask.get(i);
    }
  }

  template <typename F> static buffer_t bits(bytes_t size, F &&is_set) {
    buffer_t buffer(size);
    for (bits_t k = 0; k < size * 8; k++) {
      if (is_set(k)) {
        buffer[size - 1 - k / 8] |= static_cast<u8>(1u << (k % 8));
      }
    }
    return buffer;
  }

  // The fewest longest-prefix entries giving every value its bin's code (bin 0 is the default
  // action): ORTC (Draves et al., "Constructing Optimal IP Routing Tables", INFOCOM 1999) over the
  // binary trie of the values.
  // DUPLICATED in synapse (DecisionTreeTables.cpp, feature_table_entries), which sizes the table
  // with it: change both.
  static std::vector<feature_entry_t> feature_entries(const std::vector<u32> &thresholds, bits_t value_bits) {
    struct node_t {
      u64 first;
      bits_t free_bits;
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
      nodes.push_back({first, free_bits, {}, {-1, -1}});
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
        std::set_union(nodes[left].bins.begin(), nodes[left].bins.end(), nodes[right].bins.begin(), nodes[right].bins.end(),
                       std::back_inserter(bins));
      }
      nodes[id].bins        = std::move(bins);
      nodes[id].children[0] = left;
      nodes[id].children[1] = right;
      return id;
    };

    // Top down: a node takes the bin the prefix above it gives when it can, and an entry otherwise.
    std::vector<feature_entry_t> entries;
    const auto assign = [&](const auto &self, int id, u32 inherited) -> void {
      const node_t &node = nodes[id];
      u32 bin            = inherited;
      if (!std::binary_search(node.bins.begin(), node.bins.end(), inherited)) {
        bin = node.bins.front();
        entries.push_back({node.first, static_cast<bits_t>(value_bits - node.free_bits), bin});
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

  void fill_feature_table(u8 index, feature_t &feature, const std::vector<u32> &thresholds) {
    if (!feature.table.has_value()) {
      return;
    }

    const std::string &action                  = feature.table->get_actions()[0].name;
    const bits_t value_bits                    = feature.value_size * 8;
    const std::vector<feature_entry_t> entries = feature_entries(thresholds, value_bits);

    feature.entries += entries.size();
    if (feature.entries > feature.table->get_capacity()) {
      ERROR("[%s] Tree %u does not fit table %s: %lu entries, room for %lu", name.c_str(), index, feature.table->get_name().c_str(), feature.entries,
            feature.table->get_capacity());
    }

    for (const feature_entry_t &entry : entries) {
      buffer_t key(feature.value_size);
      key.set(0, feature.value_size, entry.value);
      const bits_t free_bits = value_bits - entry.prefix_bits;
      const buffer_t mask    = bits(feature.value_size, [free_bits](bits_t k) { return k >= free_bits; });
      const buffer_t code    = bits(feature.code_size, [&entry](bits_t k) { return k < entry.bin; });

      buffer_t tree_key, tree_mask;
      prepend_tree(index, key, mask, tree_key, tree_mask);
      // The longest prefix wins: the lowest priority value does.
      feature.table->add_entry_ternary(tree_key, tree_mask, value_bits - entry.prefix_bits, action, {code});
    }
  }

  // Bits below `first` set, from `last` up clear, the rest don't-care.
  static void append_code_match(const feature_t &feature, const bins_t &bins, std::vector<u8> &key, std::vector<u8> &mask) {
    const buffer_t value = bits(feature.code_size, [&bins](bits_t k) { return k < bins.first; });
    const buffer_t care  = bits(feature.code_size, [&bins](bits_t k) { return k < bins.first || k >= bins.last; });
    for (bytes_t i = 0; i < feature.code_size; i++) {
      key.push_back(value.get(i));
      mask.push_back(care.get(i));
    }
  }

  void fill_tree_table(u8 tree_index, u32 node, const std::vector<bins_t> &bins) {
    libnf::DecisionTree *tree = trees.at(tree_index).tree;
    u32 feature, threshold, left, right;
    if (libnf::decision_tree_get_split(tree, node, &feature, &threshold, &left, &right)) {
      const std::vector<u32> &thresholds = trees.at(tree_index).thresholds[feature];
      const u32 index                    = static_cast<u32>(std::lower_bound(thresholds.begin(), thresholds.end(), threshold) - thresholds.begin());

      // At most the threshold: bins up to its own. Above it: the bins after.
      std::vector<bins_t> left_bins  = bins;
      left_bins[feature].last        = std::min(left_bins[feature].last, index);
      std::vector<bins_t> right_bins = bins;
      right_bins[feature].first      = std::max(right_bins[feature].first, index + 1);

      if (left_bins[feature].first <= left_bins[feature].last) {
        fill_tree_table(tree_index, left, left_bins);
      }
      if (right_bins[feature].first <= right_bins[feature].last) {
        fill_tree_table(tree_index, right, right_bins);
      }
      return;
    }

    int leaf_value = 0;
    libnf::decision_tree_get_value(tree, node, &leaf_value);

    std::vector<u8> key{tree_index};
    std::vector<u8> mask{0xff};
    for (size_t i = 0; i < features.size(); i++) {
      if (features[i].table.has_value()) {
        append_code_match(features[i], bins[i], key, mask);
      }
    }

    buffer_t value(VALUE_SIZE);
    value.set(0, VALUE_SIZE, static_cast<u32>(leaf_value));

    tree_table.add_entry_ternary(buffer_t(key.data(), key.size()), buffer_t(mask.data(), mask.size()), 0, tree_table.get_actions()[0].name, {value});
  }
};

} // namespace sycon
