#include <LibBDD/Config.h>
#include <LibBDD/BDD.h>
#include <LibBDD/CallPath.h>
#include <LibCore/Expr.h>
#include <LibCore/Solver.h>
#include <LibCore/Debug.h>

namespace LibBDD {

using LibCore::expr_addr_to_obj_addr;
using LibCore::solver_toolbox;

std::optional<addr_t> get_obj_from_call(const Call *node_call) {
  std::optional<addr_t> addr;

  assert(node_call && "Invalid call node");
  const call_t &call = node_call->get_call();

  klee::ref<klee::Expr> obj;

  if (call.function_name == "vector_borrow" || call.function_name == "vector_return") {
    obj = call.args.at("vector").expr;
    assert(!obj.isNull() && "Invalid vector object");
  } else if (call.function_name == "map_get" || call.function_name == "map_put") {
    obj = call.args.at("map").expr;
    assert(!obj.isNull() && "Invalid map object");
  } else if (call.function_name == "dchain_allocate_new_index" || call.function_name == "dchain_is_index_allocated" ||
             call.function_name == "dchain_rejuvenate_index") {
    obj = call.args.at("chain").expr;
    assert(!obj.isNull() && "Invalid dchain object");
  } else if (call.function_name == "tb_is_tracing" || call.function_name == "tb_trace" || call.function_name == "tb_update_and_check") {
    obj = call.args.at("tb").expr;
    assert(!obj.isNull() && "Invalid token bucket object");
  }

  if (!obj.isNull()) {
    addr = expr_addr_to_obj_addr(obj);
  }

  return addr;
}

dchain_config_t get_dchain_config_from_bdd(const BDD &bdd, addr_t dchain_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "dchain_allocate")
      continue;

    klee::ref<klee::Expr> chain_out   = call.args.at("chain_out").out;
    klee::ref<klee::Expr> index_range = call.args.at("index_range").expr;

    assert(!chain_out.isNull() && "Invalid chain_out");
    assert(!index_range.isNull() && "Invalid index_range");

    addr_t chain_out_addr = expr_addr_to_obj_addr(chain_out);

    if (chain_out_addr != dchain_addr)
      continue;

    u64 index_range_value = solver_toolbox.value_from_expr(index_range);
    return dchain_config_t{index_range_value};
  }

  panic("Should have found dchain configuration");
}

bits_t get_key_size(const BDD &bdd, addr_t addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name == "map_allocate") {
      klee::ref<klee::Expr> _map = call.args.at("map_out").out;
      assert(!_map.isNull() && "Invalid map_out");

      addr_t _map_addr = expr_addr_to_obj_addr(_map);
      if (_map_addr != addr)
        continue;

      klee::ref<klee::Expr> key_size = call.args.at("key_size").expr;
      assert(!key_size.isNull() && "Invalid key_size");

      return solver_toolbox.value_from_expr(key_size);
    }

    if (call.function_name == "cms_allocate") {
      klee::ref<klee::Expr> _cms = call.args.at("cms").expr;
      assert(!_cms.isNull() && "Invalid cms");

      addr_t _cms_addr = expr_addr_to_obj_addr(_cms);
      if (_cms_addr != addr)
        continue;

      klee::ref<klee::Expr> key_size = call.args.at("key_size").expr;
      assert(!key_size.isNull() && "Invalid key_size");

      return solver_toolbox.value_from_expr(key_size);
    }

    if (call.function_name == "bf_allocate") {
      klee::ref<klee::Expr> _bf = call.args.at("bf").expr;
      assert(!_bf.isNull() && "Invalid bf");

      addr_t _bf_addr = expr_addr_to_obj_addr(_bf);
      if (_bf_addr != addr)
        continue;

      klee::ref<klee::Expr> key_size = call.args.at("key_size").expr;
      assert(!key_size.isNull() && "Invalid key_size");

      return solver_toolbox.value_from_expr(key_size);
    }
  }

  panic("Should have found at least one node with a key");
}

map_config_t get_map_config_from_bdd(const BDD &bdd, addr_t map_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "map_allocate")
      continue;

    klee::ref<klee::Expr> capacity = call.args.at("capacity").expr;
    klee::ref<klee::Expr> key_size = call.args.at("key_size").expr;
    klee::ref<klee::Expr> map_out  = call.args.at("map_out").out;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!key_size.isNull() && "Invalid key_size");
    assert(!map_out.isNull() && "Invalid map_out");

    addr_t map_out_addr = expr_addr_to_obj_addr(map_out);
    if (map_out_addr != map_addr)
      continue;

    u64 capacity_value    = solver_toolbox.value_from_expr(capacity);
    bits_t key_size_value = solver_toolbox.value_from_expr(key_size) * 8;

    return map_config_t{capacity_value, static_cast<bits_t>(key_size_value)};
  }

  panic("Should have found map configuration");
}

vector_config_t get_vector_config_from_bdd(const BDD &bdd, addr_t vector_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "vector_allocate")
      continue;

    klee::ref<klee::Expr> capacity   = call.args.at("capacity").expr;
    klee::ref<klee::Expr> elem_size  = call.args.at("elem_size").expr;
    klee::ref<klee::Expr> vector_out = call.args.at("vector_out").out;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!elem_size.isNull() && "Invalid elem_size");
    assert(!vector_out.isNull() && "Invalid vector_out");

    addr_t vector_out_addr = expr_addr_to_obj_addr(vector_out);
    if (vector_out_addr != vector_addr)
      continue;

    u64 capacity_value     = solver_toolbox.value_from_expr(capacity);
    bits_t elem_size_value = solver_toolbox.value_from_expr(elem_size) * 8;

    return vector_config_t{capacity_value, elem_size_value};
  }

  panic("Should have found vector configuration");
}

cms_config_t get_cms_config_from_bdd(const BDD &bdd, addr_t cms_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "cms_allocate")
      continue;

    klee::ref<klee::Expr> height           = call.args.at("height").expr;
    klee::ref<klee::Expr> width            = call.args.at("width").expr;
    klee::ref<klee::Expr> key_size         = call.args.at("key_size").expr;
    klee::ref<klee::Expr> cleanup_interval = call.args.at("cleanup_interval").expr;
    klee::ref<klee::Expr> cms_out          = call.args.at("cms_out").out;

    assert(!height.isNull() && "Invalid height");
    assert(!width.isNull() && "Invalid width");
    assert(!key_size.isNull() && "Invalid key_size");
    assert(!cleanup_interval.isNull() && "Invalid cleanup_interval");
    assert(!cms_out.isNull() && "Invalid cms_out");

    addr_t cms_out_addr = expr_addr_to_obj_addr(cms_out);
    if (cms_out_addr != cms_addr)
      continue;

    u64 height_value                 = solver_toolbox.value_from_expr(height);
    u64 width_value                  = solver_toolbox.value_from_expr(width);
    bits_t key_size_value            = solver_toolbox.value_from_expr(key_size) * 8;
    time_ns_t cleanup_interval_value = solver_toolbox.value_from_expr(cleanup_interval);

    return cms_config_t{height_value, width_value, key_size_value, cleanup_interval_value};
  }

  panic("Should have found cms configuration");
}

crc32_hasher_config_t get_crc32_hasher_config_from_bdd(const BDD &bdd, addr_t hasher_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "crc32_hasher_init")
      continue;

    klee::ref<klee::Expr> hasher     = call.args.at("hasher").expr;
    klee::ref<klee::Expr> polynomial = call.args.at("polynomial").expr;
    klee::ref<klee::Expr> reversed   = call.args.at("reversed").expr;
    klee::ref<klee::Expr> init_value = call.args.at("init").expr;
    klee::ref<klee::Expr> xor_out    = call.args.at("xor_out").expr;

    assert(!hasher.isNull() && "Invalid hasher");
    assert(!polynomial.isNull() && "Invalid polynomial");
    assert(!reversed.isNull() && "Invalid reversed");
    assert(!init_value.isNull() && "Invalid init");
    assert(!xor_out.isNull() && "Invalid xor_out");

    if (expr_addr_to_obj_addr(hasher) != hasher_addr)
      continue;

    return crc32_hasher_config_t{
        .polynomial = static_cast<u32>(solver_toolbox.value_from_expr(polynomial)),
        .reversed   = solver_toolbox.value_from_expr(reversed) != 0,
        .init       = static_cast<u32>(solver_toolbox.value_from_expr(init_value)),
        .xor_out    = static_cast<u32>(solver_toolbox.value_from_expr(xor_out)),
    };
  }

  panic("Should have found crc32 hasher configuration");
}

std::optional<vector_periodic_clear_t> get_vector_periodic_clear_from_bdd(const BDD &bdd, addr_t vector_addr) {
  std::optional<vector_periodic_clear_t> clear;

  bdd.get_root()->visit_nodes([&](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const call_t &call = dynamic_cast<const Call *>(node)->get_call();
    if (call.function_name != "vector_periodic_clear") {
      return BDDNodeVisitAction::Continue;
    }

    if (expr_addr_to_obj_addr(call.args.at("vector").expr) != vector_addr) {
      return BDDNodeVisitAction::Continue;
    }

    const time_ns_t interval = solver_toolbox.value_from_expr(call.args.at("interval").expr);
    const size_t position    = node->get_prev_functions({"vector_periodic_clear"}).size();
    assert((!clear.has_value() || clear->interval == interval) && "A vector cleared at two intervals");
    assert((!clear.has_value() || clear->position_in_clearing_order == position) && "A vector cleared at two points of the clearing order");
    clear = vector_periodic_clear_t{interval, position};
    return BDDNodeVisitAction::Continue;
  });

  return clear;
}

bf_config_t get_bf_config_from_bdd(const BDD &bdd, addr_t bf_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "bf_allocate")
      continue;

    klee::ref<klee::Expr> height           = call.args.at("height").expr;
    klee::ref<klee::Expr> width            = call.args.at("width").expr;
    klee::ref<klee::Expr> key_size         = call.args.at("key_size").expr;
    klee::ref<klee::Expr> cleanup_interval = call.args.at("cleanup_interval").expr;
    klee::ref<klee::Expr> bf_out           = call.args.at("bf_out").out;

    assert(!height.isNull() && "Invalid height");
    assert(!width.isNull() && "Invalid width");
    assert(!key_size.isNull() && "Invalid key_size");
    assert(!cleanup_interval.isNull() && "Invalid cleanup_interval");
    assert(!bf_out.isNull() && "Invalid bf_out");

    addr_t bf_out_addr = expr_addr_to_obj_addr(bf_out);
    if (bf_out_addr != bf_addr)
      continue;

    u64 height_value                 = solver_toolbox.value_from_expr(height);
    u64 width_value                  = solver_toolbox.value_from_expr(width);
    bits_t key_size_value            = solver_toolbox.value_from_expr(key_size) * 8;
    time_ns_t cleanup_interval_value = solver_toolbox.value_from_expr(cleanup_interval);

    return bf_config_t{height_value, width_value, key_size_value, cleanup_interval_value};
  }

  panic("Should have found bf configuration");
}

cht_config_t get_cht_config_from_bdd(const BDD &bdd, addr_t cht_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "cht_fill_cht")
      continue;

    klee::ref<klee::Expr> capacity = call.args.at("backend_capacity").expr;
    klee::ref<klee::Expr> height   = call.args.at("cht_height").expr;
    klee::ref<klee::Expr> cht      = call.args.at("cht").expr;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!height.isNull() && "Invalid height");
    assert(!cht.isNull() && "Invalid cht");

    addr_t _cht_addr = expr_addr_to_obj_addr(cht);
    if (_cht_addr != cht_addr)
      continue;

    u64 capacity_value = solver_toolbox.value_from_expr(capacity);
    u64 height_value   = solver_toolbox.value_from_expr(height);

    return cht_config_t{capacity_value, height_value};
  }

  panic("Should have found cht configuration");
}

lpm_config_t get_lpm_config_from_bdd(const BDD &bdd, addr_t lpm_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "lpm_allocate")
      continue;

    klee::ref<klee::Expr> capacity = call.args.at("capacity").expr;
    klee::ref<klee::Expr> key_size = call.args.at("key_size").expr;
    klee::ref<klee::Expr> lpm_out  = call.args.at("lpm_out").out;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!key_size.isNull() && "Invalid key_size");
    assert(!lpm_out.isNull() && "Invalid lpm_out");

    if (expr_addr_to_obj_addr(lpm_out) != lpm_addr)
      continue;

    const u64 capacity_value    = solver_toolbox.value_from_expr(capacity);
    const bits_t key_size_value = solver_toolbox.value_from_expr(key_size) * 8;

    return lpm_config_t{capacity_value, key_size_value};
  }

  panic("LPM %lu not allocated in the BDD's init", lpm_addr);
}

cache_config_t get_cache_config_from_bdd(const BDD &bdd, addr_t cache_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "cache_allocate")
      continue;

    klee::ref<klee::Expr> capacity  = call.args.at("capacity").expr;
    klee::ref<klee::Expr> key_size  = call.args.at("key_size").expr;
    klee::ref<klee::Expr> cache_out = call.args.at("cache_out").out;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!key_size.isNull() && "Invalid key_size");
    assert(!cache_out.isNull() && "Invalid cache_out");

    if (expr_addr_to_obj_addr(cache_out) != cache_addr)
      continue;

    const u64 capacity_value    = solver_toolbox.value_from_expr(capacity);
    const bits_t key_size_value = solver_toolbox.value_from_expr(key_size) * 8;

    return cache_config_t{capacity_value, key_size_value};
  }

  panic("Cache %lu not allocated in the BDD's init", cache_addr);
}

// What the NF loads into the tree from a file at init, as the model of decision_tree_from_file
// traces it: the nodes; per feature, how many thresholds; and the thresholds themselves, ascending,
// in max_bins[i] - 1 slots per feature, one feature after the other (at least one slot).
static void load_decision_tree_contents(const std::vector<Call *> &init, addr_t tree_addr, decision_tree_config_t &cfg) {
  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();
    if (call.function_name != "decision_tree_from_file" || expr_addr_to_obj_addr(call.args.at("tree").expr) != tree_addr ||
        !call.args.contains("thresholds")) {
      continue;
    }

    klee::ref<klee::Expr> num_thresholds = call.args.at("num_thresholds").in;
    klee::ref<klee::Expr> thresholds     = call.args.at("thresholds").in;
    assert_or_panic(num_thresholds->getWidth() == cfg.max_bins.size() * 32, "Decision tree %lu: one threshold count per feature", tree_addr);

    cfg.nodes = solver_toolbox.value_from_expr(call.args.at("nodes").expr);
    if (call.args.contains("min_value") && call.args.contains("max_value")) {
      cfg.min_value = static_cast<i32>(static_cast<u32>(solver_toolbox.value_from_expr(call.args.at("min_value").expr)));
      cfg.max_value = static_cast<i32>(static_cast<u32>(solver_toolbox.value_from_expr(call.args.at("max_value").expr)));
    }
    assert_or_panic(*cfg.nodes <= cfg.capacity, "Decision tree %lu: loads more nodes than it holds", tree_addr);

    cfg.thresholds.emplace();
    u64 slot = 0;
    for (size_t i = 0; i < cfg.max_bins.size(); i++) {
      const u64 count = solver_toolbox.value_from_expr(solver_toolbox.exprBuilder->Extract(num_thresholds, i * 32, 32));
      assert_or_panic(count < cfg.max_bins[i], "Decision tree %lu: feature %lu has more thresholds than bins", tree_addr, i);
      std::vector<u32> feature;
      for (u64 k = 0; k < count; k++) {
        feature.push_back(solver_toolbox.value_from_expr(solver_toolbox.exprBuilder->Extract(thresholds, (slot + k) * 32, 32)));
      }
      cfg.thresholds->push_back(feature);
      slot += cfg.max_bins[i] - 1;
    }
    return;
  }
}

decision_tree_config_t get_decision_tree_config_from_bdd(const BDD &bdd, addr_t tree_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "decision_tree_allocate")
      continue;

    klee::ref<klee::Expr> capacity     = call.args.at("capacity").expr;
    klee::ref<klee::Expr> num_features = call.args.at("num_features").expr;
    klee::ref<klee::Expr> max_bins     = call.args.at("max_bins").in;
    klee::ref<klee::Expr> tree_out     = call.args.at("tree_out").out;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!num_features.isNull() && "Invalid num_features");
    assert(!max_bins.isNull() && "Invalid max_bins");
    assert(!tree_out.isNull() && "Invalid tree_out");

    if (expr_addr_to_obj_addr(tree_out) != tree_addr)
      continue;

    decision_tree_config_t cfg;
    cfg.capacity = solver_toolbox.value_from_expr(capacity);

    // The bins are an array of 32-bit numbers in memory, the first one in the lowest bits.
    const u64 features = solver_toolbox.value_from_expr(num_features);
    assert_or_panic(max_bins->getWidth() == features * 32, "Decision tree %lu: the bins do not match the number of features", tree_addr);
    for (u64 i = 0; i < features; i++) {
      cfg.max_bins.push_back(solver_toolbox.value_from_expr(solver_toolbox.exprBuilder->Extract(max_bins, i * 32, 32)));
    }

    load_decision_tree_contents(init, tree_addr, cfg);
    return cfg;
  }

  panic("Decision tree %lu not allocated in the BDD's init", tree_addr);
}

tb_config_t get_tb_config_from_bdd(const BDD &bdd, addr_t tb_addr) {
  const std::vector<Call *> &init = bdd.get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name != "tb_allocate")
      continue;

    klee::ref<klee::Expr> capacity = call.args.at("capacity").expr;
    klee::ref<klee::Expr> rate     = call.args.at("rate").expr;
    klee::ref<klee::Expr> burst    = call.args.at("burst").expr;
    klee::ref<klee::Expr> key_size = call.args.at("key_size").expr;
    klee::ref<klee::Expr> tb_out   = call.args.at("tb_out").out;

    assert(!capacity.isNull() && "Invalid capacity");
    assert(!rate.isNull() && "Invalid rate");
    assert(!burst.isNull() && "Invalid burst");
    assert(!key_size.isNull() && "Invalid key_size");
    assert(!tb_out.isNull() && "Invalid tb_out");

    addr_t tb_out_addr = expr_addr_to_obj_addr(tb_out);
    if (tb_out_addr != tb_addr)
      continue;

    u64 capacity_value    = solver_toolbox.value_from_expr(capacity);
    Bps_t rate_value      = solver_toolbox.value_from_expr(rate);
    bytes_t burst_value   = solver_toolbox.value_from_expr(burst);
    bits_t key_size_value = solver_toolbox.value_from_expr(key_size) * 8;

    return tb_config_t{capacity_value, rate_value, burst_value, key_size_value};
  }

  panic("Should have found tb configuration");
}

} // namespace LibBDD