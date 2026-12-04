#include <LibBDD/BDD.h>
#include <LibBDD/Unroll.h>
#include <LibBDD/CallPathsGroups.h>
#include <LibBDD/Visitors/Visitor.h>
#include <LibCore/Solver.h>
#include <LibCore/Expr.h>
#include <LibCore/Debug.h>

#include <unordered_map>
#include <set>
#include <iostream>
#include <optional>
#include <list>

namespace LibBDD {

using LibCore::constraint_from_expr;
using LibCore::dbg_mode_active;
using LibCore::expr_addr_to_obj_addr;
using LibCore::expr_struct_t;
using LibCore::expr_to_string;
using LibCore::is_bool;
using LibCore::simplify;
using LibCore::solver_toolbox;

namespace {
const std::unordered_set<std::string> ignored_functions{
    "start_time",
    "current_time",
    "loop_invariant_consume",
    "loop_invariant_produce",
    "packet_receive",
    "packet_state_total_length",
    "packet_get_unread_length",
};

constexpr const char *const init_to_process_trigger_function = "packet_receive";

const std::unordered_set<std::string> symbols_in_skippable_conditions{
    "received_a_packet",
    "loop_termination",
};

const std::unordered_set<std::string> routing_functions{
    "packet_send",
    "packet_free",
    "packet_broadcast",
};

const std::unordered_map<std::string, std::unordered_set<std::string>> symbols_from_call{
    {"current_time", {"next_time"}},
    {"packet_receive", {"DEVICE", "pkt_len"}},
    {"start_time", {}},

    {"packet_borrow_next_chunk", {}},
    {"packet_return_chunk", {}},
    {"packet_get_unread_length", {}},
    {"packet_state_total_length", {}},
    {"packet_send", {}},
    {"packet_free", {}},

    {"loop_invariant_consume", {}},
    {"loop_invariant_produce", {}},

    {"map_allocate", {"map_allocation_succeeded"}},
    {"map_get", {"map_has_this_key", "allocated_index"}},
    {"map_put", {}},
    {"map_erase", {}},
    {"map_size", {"map_size"}},

    {"vector_allocate", {"vector_alloc_success"}},
    {"vector_borrow", {"vector_data"}},
    {"vector_return", {}},
    {"vector_sample_lt", {"found_sample", "sample_index"}},
    {"vector_periodic_clear", {"cleared"}},
    {"vector_inc_or_swap", {"pair_out"}},

    {"dchain_allocate", {"is_dchain_allocated"}},
    {"dchain_is_index_allocated", {"is_index_allocated"}},
    {"dchain_allocate_new_index", {"not_out_of_space", "new_index"}},
    {"dchain_rejuvenate_index", {}},
    {"dchain_free_index", {}},

    {"cms_allocate", {"cms_allocation_succeeded"}},
    {"cms_count_min", {"min_estimate"}},
    {"cms_increment", {}},
    {"cms_periodic_cleanup", {"cleanup_success"}},

    {"bf_allocate", {"bf_allocation_succeeded"}},
    {"bf_set", {}},
    {"bf_query", {"bf_query_estimate"}},
    {"bf_periodic_cleanup", {"cleanup_success"}},

    {"tb_allocate", {"tb_allocation_succeeded"}},
    {"tb_is_tracing", {"is_tracing", "index_out"}},
    {"tb_trace", {"successfuly_tracing", "index_out"}},
    {"tb_update_and_check", {"pass"}},
    {"tb_expire", {"number_of_freed_flows"}},

    {"lpm_allocate", {"lpm_alloc_success"}},
    {"lpm_lookup", {"lpm_lookup_match", "lpm_lookup_result"}},
    {"lpm_update", {"lpm_update_elem_result"}},

    {"cache_allocate", {"cache_alloc_success"}},
    {"cache_get", {"cache_has_this_key", "cache_value"}},
    {"cache_put", {}},

    {"decision_tree_allocate", {"decision_tree_alloc_success"}},
    {"decision_tree_split", {"decision_tree_split_success", "decision_tree_left", "decision_tree_right"}},
    {"decision_tree_set_value", {"decision_tree_set_value_success"}},
    {"decision_tree_from_file", {"decision_tree_load_success"}},
    {"decision_tree_predict", {"decision_tree_prediction"}},

    {"rte_lcore_count", {"lcores"}},
    {"rte_ether_addr_hash", {"rte_ether_addr_hash"}},

    {"nf_set_rte_ipv4_udptcp_checksum", {"checksum"}},

    {"expire_items_single_map", {"number_of_freed_flows"}},
    {"expire_items_single_map_iteratively", {"number_of_freed_flows"}},

    {"cht_fill_cht", {"cht_fill_cht_successful"}},
    {"cht_find_preferred_available_backend", {"chosen_backend", "prefered_backend_found"}},

    {"hash_obj", {"hash"}},
    {"hash_obj_symmetric", {"hash"}},

    {"crc32_hasher_init", {}},
    {"crc32_hasher_hash", {"hash"}},

    {"dns_get_response", {"dns_name", "dns_address", "dns_response_found"}},

    {"count_trailing_zeros", {"trailing_zeros"}},
    {"find_first_set_bit", {"first_set_bit"}},
    {"min", {"min"}},
    {"max", {"max"}},
    {"rotate_left", {"rotated"}},
    {"power_of_two", {"power_of_two"}},
    {"divide", {"quotient"}},
    {"approximate_square", {"approximate_square"}},
    {"ln", {"ln"}},

    // Unrolled arithmetic (see Unroll.h).
    {"op_add", {"unrolled"}},
    {"op_sub", {"unrolled"}},
    {"op_mul", {"unrolled"}},
    {"op_udiv", {"unrolled"}},
    {"op_sdiv", {"unrolled"}},
    {"op_urem", {"unrolled"}},
    {"op_srem", {"unrolled"}},
    {"op_and", {"unrolled"}},
    {"op_or", {"unrolled"}},
    {"op_xor", {"unrolled"}},
    {"op_not", {"unrolled"}},
    {"op_shl", {"unrolled"}},
    {"op_lshr", {"unrolled"}},
    {"op_ashr", {"unrolled"}},
};

typedef Symbols (*SymbolsExtractor)(const call_t &call, const Symbols &symbols);

Symbols packet_chunks_symbol_extractor(const call_t &call, const Symbols &symbols) {
  assert(call.function_name == "packet_borrow_next_chunk" && "Unexpected function");

  const extra_var_t &extra_var       = call.extra_vars.at("the_chunk");
  klee::ref<klee::Expr> packet_chunk = extra_var.second;

  symbol_t symbol = symbols.get("packet_chunks");
  symbol.expr     = packet_chunk;

  Symbols extracted_symbols;
  extracted_symbols.add(symbol);

  return extracted_symbols;
}

const std::unordered_map<std::string, SymbolsExtractor> special_symbols_extractors{
    {"packet_borrow_next_chunk", packet_chunks_symbol_extractor},
};

bool is_skip_function(const call_t &call) {
  return std::find(ignored_functions.begin(), ignored_functions.end(), call.function_name) != ignored_functions.end();
}

bool is_routing_function(const call_t &call) {
  return std::find(routing_functions.begin(), routing_functions.end(), call.function_name) != routing_functions.end();
}

bool is_skip_condition(klee::ref<klee::Expr> condition) {
  std::unordered_set<std::string> symbols = symbol_t::get_symbols_names(condition);

  for (const std::string &symbol : symbols) {
    auto base_symbol_comparator = [symbol](const std::string &s) { return symbol.find(s) != std::string::npos; };

    auto found_it = std::find_if(symbols_in_skippable_conditions.begin(), symbols_in_skippable_conditions.end(), base_symbol_comparator);

    if (found_it != symbols_in_skippable_conditions.end())
      return true;
  }

  return false;
}

Route *route_node_from_call(const call_t &call, bdd_node_id_t id, SymbolManager *symbol_manager) {
  assert(is_routing_function(call) && "Unexpected function");

  if (call.function_name == "packet_free") {
    return new Route(id, symbol_manager, RouteOp::Drop);
  }

  if (call.function_name == "packet_broadcast") {
    return new Route(id, symbol_manager, RouteOp::Broadcast);
  }

  assert(call.function_name == "packet_send" && "Unexpected function");

  klee::ref<klee::Expr> dst_device = call.args.at("dst_device").expr;
  assert(!dst_device.isNull() && "Null dst_device");

  return new Route(id, symbol_manager, RouteOp::Forward, dst_device);
}

call_t get_successful_call(const std::vector<call_path_t *> &call_paths) {
  assert(!call_paths.empty() && "No call paths");

  for (call_path_t *cp : call_paths) {
    assert(cp->calls.size() && "No calls");
    const call_t &call = cp->calls[0];

    if (call.ret.isNull()) {
      return call;
    }

    klee::ref<klee::Expr> zero    = solver_toolbox.exprBuilder->Constant(0, call.ret->getWidth());
    klee::ref<klee::Expr> eq_zero = solver_toolbox.exprBuilder->Eq(call.ret, zero);
    const bool is_ret_success     = solver_toolbox.is_expr_always_false(cp->constraints, eq_zero);

    if (is_ret_success) {
      return call;
    }
  }

  // No function with successful return.
  assert_or_panic(!call_paths[0]->calls.empty(), "No calls in first call path");
  return call_paths[0]->calls[0];
}

klee::ref<klee::Expr> simplify_constraint(klee::ref<klee::Expr> constraint) {
  assert(!constraint.isNull() && "Null constraint");

  klee::ref<klee::Expr> simplified = simplify(constraint);

  if (is_bool(simplified))
    return simplified;

  klee::Expr::Width width           = simplified->getWidth();
  klee::ref<klee::Expr> zero        = solver_toolbox.exprBuilder->Constant(0, width);
  klee::ref<klee::Expr> is_not_zero = solver_toolbox.exprBuilder->Ne(simplified, zero);

  return is_not_zero;
}

klee::ref<klee::Expr> negate_and_simplify_constraint(klee::ref<klee::Expr> constraint) {
  assert(!constraint.isNull() && "Null constraint");

  klee::ref<klee::Expr> simplified = simplify(constraint);

  if (is_bool(simplified))
    return solver_toolbox.exprBuilder->Not(simplified);

  klee::Expr::Width width       = simplified->getWidth();
  klee::ref<klee::Expr> zero    = solver_toolbox.exprBuilder->Constant(0, width);
  klee::ref<klee::Expr> is_zero = solver_toolbox.exprBuilder->Eq(simplified, zero);

  return is_zero;
}

std::optional<symbol_t> get_generated_symbol(const call_t &call, const std::string &base) {
  if (symbol_t::is_symbol(call.ret)) {
    symbol_t symbol(call.ret);
    if (base == symbol.base) {
      return symbol;
    }
  }

  for (const auto &[arg_name, arg] : call.args) {
    if (symbol_t::is_symbol(arg.out)) {
      symbol_t symbol(arg.out);
      if (base == symbol.base) {
        return symbol;
      }
    }
  }

  for (const auto &[extra_var_name, extra_var] : call.extra_vars) {
    if (symbol_t::is_symbol(extra_var.second)) {
      symbol_t symbol(extra_var.second);
      if (base == symbol.base) {
        return symbol;
      }
    }
  }

  for (const auto &[arg_name, arg] : call.args) {
    if (symbol_t::is_symbol(arg.expr)) {
      symbol_t symbol(arg.expr);
      if (base == symbol.base) {
        return symbol;
      }
    }
  }

  return {};
}

Symbols get_generated_symbols(const call_t &call, Symbols &symbols, std::unordered_map<std::string, size_t> &base_symbols_generated) {
  Symbols generated_symbols;

  auto extractor_it = special_symbols_extractors.find(call.function_name);
  if (extractor_it != special_symbols_extractors.end()) {
    return extractor_it->second(call, symbols);
  }

  auto base_symbols_it = symbols_from_call.find(call.function_name);
  if (base_symbols_it == symbols_from_call.end()) {
    panic("Unable to extrapolate generate symbols from unknown function '%s'", call.function_name.c_str());
  }

  for (const std::string &base : base_symbols_it->second) {
    std::optional<symbol_t> symbol = get_generated_symbol(call, base);
    if (symbol.has_value()) {
      generated_symbols.add(symbol.value());
    }
  }

  return generated_symbols;
}

void pop_call_paths(call_paths_view_t &call_paths_view) {
  for (call_path_t *cp : call_paths_view.data) {
    assert(cp->calls.size() && "No calls");
    cp->calls.erase(cp->calls.begin());
  }
}

BDDNode *bdd_from_call_paths(call_paths_view_t call_paths_view, SymbolManager *symbol_manager, BDDNodeManager &node_manager,
                             std::vector<Call *> &init, bdd_node_id_t &id, klee::ConstraintSet &base_constraints, bool in_init_mode,
                             std::unordered_map<std::string, size_t> base_symbols_generated) {
  BDDNode *root = nullptr;
  BDDNode *leaf = nullptr;

  assert(!call_paths_view.data.empty() && "No call paths");
  if (call_paths_view.data[0]->calls.size() == 0) {
    return root;
  }

  Symbols symbols = call_paths_view.get_symbols();

  while (!call_paths_view.data.empty()) {
    CallPathsGroup group(call_paths_view, in_init_mode);

    const call_paths_view_t &on_true  = group.get_on_true();
    const call_paths_view_t &on_false = group.get_on_false();

    assert(!on_true.data.empty() && "No call paths");
    if (on_true.data[0]->calls.size() == 0) {
      break;
    }

    if (on_false.data.empty()) {
      call_paths_view = on_true;

      const call_t call               = get_successful_call(call_paths_view.data);
      const Symbols generated_symbols = get_generated_symbols(call, symbols, base_symbols_generated);

      std::cerr << "\n";
      std::cerr << "==================================\n";
      std::cerr << "Call: " << call << "\n";
      std::cerr << "Call paths:\n";
      for (const call_path_t *cp : call_paths_view.data)
        std::cerr << "  " << cp->file_name << "\n";
      std::cerr << "Generated symbols (" << generated_symbols.size() << "):\n";
      for (const symbol_t &symbol : generated_symbols.get())
        std::cerr << "  " << expr_to_string(symbol.expr, true) << "\n";
      std::cerr << "==================================\n";

      if (call.function_name == init_to_process_trigger_function) {
        in_init_mode = false;
        for (klee::ref<klee::Expr> common_constraint : group.get_common_constraints()) {
          klee::ConstraintManager(base_constraints).addConstraint(common_constraint);
        }
      }

      if (is_skip_function(call)) {
        pop_call_paths(call_paths_view);
        continue;
      }

      if (in_init_mode) {
        Call *node = new Call(id, symbol_manager, call, generated_symbols);
        node_manager.add_node(node);
        id++;

        if (!init.empty()) {
          init.back()->set_next(node);
          node->set_prev(init.back());
        }

        init.push_back(node);
      } else {
        BDDNode *node;

        if (is_routing_function(call)) {
          node = route_node_from_call(call, id, symbol_manager);
        } else {
          node = new Call(id, symbol_manager, call, generated_symbols);
        }

        node_manager.add_node(node);
        id++;

        if (root == nullptr) {
          root = node;
          leaf = node;
        } else {
          leaf->set_next(node);
          node->set_prev(leaf);
          leaf = node;
        }
      }

      pop_call_paths(call_paths_view);
    } else {
      klee::ref<klee::Expr> discriminating_constraint = group.get_discriminating_constraint();

      klee::ref<klee::Expr> condition     = simplify_constraint(discriminating_constraint);
      klee::ref<klee::Expr> not_condition = negate_and_simplify_constraint(discriminating_constraint);

      std::cerr << "\n";
      std::cerr << "==================================\n";
      std::cerr << "Condition: " << expr_to_string(condition, true) << "\n";
      std::cerr << "On true call paths:\n";
      for (const call_path_t *cp : on_true.data)
        std::cerr << "  " << cp->file_name << "\n";
      std::cerr << "On False call paths:\n";
      for (const call_path_t *cp : on_false.data)
        std::cerr << "  " << cp->file_name << "\n";
      std::cerr << "==================================\n";

      if (is_skip_condition(condition)) {
        // Assumes the right path is the one with the most call paths (or the on
        // true path, somewhat arbitrarily...)
        if (on_true.data.size() >= on_false.data.size()) {
          call_paths_view = on_true;
        } else {
          call_paths_view = on_false;
        }
        continue;
      }

      Branch *node = new Branch(id, symbol_manager, condition);
      id++;
      node_manager.add_node(node);

      BDDNode *on_true_root =
          bdd_from_call_paths(on_true, symbol_manager, node_manager, init, id, base_constraints, in_init_mode, base_symbols_generated);
      BDDNode *on_false_root =
          bdd_from_call_paths(on_false, symbol_manager, node_manager, init, id, base_constraints, in_init_mode, base_symbols_generated);

      if (!on_true_root || !on_false_root) {
        std::stringstream ss;
        const call_paths_view_t &failed_group = on_true_root == nullptr ? on_true : on_false;
        ss << "Failed to build nodes for the call paths:\n";
        for (const call_path_t *cp : failed_group.data) {
          ss << "  " << cp->file_name << "\n";
        }
        panic("%s", ss.str().c_str());
      }

      node->set_on_true(on_true_root);
      node->set_on_false(on_false_root);

      on_true_root->set_prev(node);
      on_false_root->set_prev(node);

      if (root == nullptr)
        return node;

      leaf->set_next(node);
      node->set_prev(leaf);

      return root;
    }
  }

  return root;
}

BDDNode *bdd_from_call_paths(call_paths_view_t call_paths_view, SymbolManager *symbol_manager, BDDNodeManager &node_manager,
                             std::vector<Call *> &init, bdd_node_id_t &id, klee::ConstraintSet &base_constraints) {
  bool in_init_mode = true;
  std::unordered_map<std::string, size_t> base_symbols_generated;
  BDDNode *root =
      bdd_from_call_paths(call_paths_view, symbol_manager, node_manager, init, id, base_constraints, in_init_mode, base_symbols_generated);

  // Let's make sure all symbols are unique throughout the BDD, and not only within their call paths.
  // This assumption is not met as is from the symbolic execution, but we will enforce it.
  // This makes our life easier down the line.

  std::unordered_map<std::string, std::string> translations;

  root->visit_mutable_nodes([&symbol_manager, &translations](BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    Call *call_node = dynamic_cast<Call *>(node);

    const Symbols &local_symbols = call_node->get_local_symbols();
    for (const symbol_t &symbol : local_symbols.get()) {
      if (symbol.name == "packet_chunks") {
        continue;
      }
      const symbol_t new_symbol = symbol_manager->create_symbol(symbol.base + "__" + std::to_string(node->get_id()), symbol.expr->getWidth());
      call_node->recursive_translate_symbol(symbol, new_symbol);
      translations[symbol.name] = new_symbol.name;
    }

    return BDDNodeVisitAction::Continue;
  });

  for (const auto &[old_symbol_name, new_symbol_name] : translations) {
    symbol_manager->remove_symbol(old_symbol_name);
  }

  klee::ConstraintSet new_base_constraints;
  for (klee::ref<klee::Expr> base_constraint : base_constraints) {
    klee::ref<klee::Expr> new_base_constraint = symbol_manager->translate(base_constraint, translations);
    klee::ConstraintManager(new_base_constraints).addConstraint(new_base_constraint);
  }
  base_constraints = new_base_constraints;

  return root;
}

struct next_t {
  struct obj_op_t {
    addr_t obj;
    const Call *call_node;

    bool operator==(const obj_op_t &other) const { return obj == other.obj; }
  };

  struct obj_op_hash_t {
    size_t operator()(const obj_op_t &obj_op) const { return obj_op.obj; }
  };

  typedef std::unordered_set<obj_op_t, obj_op_hash_t> objs_ops_t;

  objs_ops_t maps;
  objs_ops_t vectors;
  objs_ops_t dchains;

  int size() const { return maps.size() + vectors.size(); }

  void intersect(const next_t &other) {
    auto intersector = [](objs_ops_t &a, const objs_ops_t &b) {
      for (auto it = a.begin(); it != a.end();) {
        if (b.find(*it) == b.end()) {
          it = a.erase(it);
        } else {
          it++;
        }
      }
    };

    intersector(maps, other.maps);
    intersector(vectors, other.vectors);
    intersector(dchains, other.dchains);
  }

  bool has_obj(addr_t obj) const {
    obj_op_t mock{obj, nullptr};
    if (maps.find(mock) != maps.end()) {
      return true;
    }

    if (vectors.find(mock) != vectors.end()) {
      return true;
    }

    if (dchains.find(mock) != dchains.end()) {
      return true;
    }

    return false;
  }
};

next_t get_next_maps_and_vectors(const BDDNode *root, klee::ref<klee::Expr> index) {
  next_t candidates;

  const std::unordered_set<std::string> index_symbols = symbol_t::get_symbols_names(index);
  assert(index_symbols.size() == 1 && "Expecting a single symbol for the index");
  const std::string index_symbol = *index_symbols.begin();

  root->visit_nodes([&candidates, index_symbol](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    if (call.function_name == "map_put") {
      klee::ref<klee::Expr> map   = call.args.at("map").expr;
      klee::ref<klee::Expr> value = call.args.at("value").expr;

      if (symbol_t::get_symbols_names(value).contains(index_symbol)) {
        const addr_t map_addr = expr_addr_to_obj_addr(map);
        candidates.maps.insert({map_addr, call_node});
      }
    } else if (call.function_name == "vector_borrow") {
      klee::ref<klee::Expr> vector = call.args.at("vector").expr;
      klee::ref<klee::Expr> value  = call.args.at("index").expr;

      if (symbol_t::get_symbols_names(value).contains(index_symbol)) {
        const addr_t vector_addr = expr_addr_to_obj_addr(vector);
        candidates.vectors.insert({vector_addr, call_node});
      }
    }

    return BDDNodeVisitAction::Continue;
  });

  return candidates;
}

next_t get_allowed_coalescing_objs(std::vector<const Call *> index_allocators, addr_t obj) {
  next_t candidates;

  for (const Call *allocator : index_allocators) {
    const call_t &allocator_call = allocator->get_call();

    klee::ref<klee::Expr> allocated_index = allocator_call.args.at("index_out").out;
    klee::ref<klee::Expr> dchain          = allocator_call.args.at("chain").expr;
    const addr_t dchain_addr              = expr_addr_to_obj_addr(dchain);

    // We expect the coalescing candidates to be the same regardless of
    // where in the BDD we are. In case there is some discrepancy, then it
    // should be invalid. We thus consider only the intersection of all
    // candidates.

    next_t new_candidates = get_next_maps_and_vectors(allocator, allocated_index);
    new_candidates.dchains.insert({dchain_addr, allocator});

    if (!new_candidates.has_obj(obj)) {
      continue;
    }

    if (candidates.size() == 0) {
      candidates = new_candidates;
    } else {

      // If we can't find the current candidates in the new candidates' list,
      // then it is not true that we can coalesce them in every scenario of
      // the NF.

      candidates.intersect(new_candidates);
    }
  }

  return candidates;
}

addr_t get_vector_obj_storing_map_key(const BDD *bdd, addr_t map) {
  const std::vector<const Call *> vector_borrows = bdd->get_root()->get_future_functions({"vector_borrow"});

  for (const Call *vector_borrow : vector_borrows) {
    const call_t &vb = vector_borrow->get_call();

    klee::ref<klee::Expr> vector_expr     = vb.args.at("vector").expr;
    klee::ref<klee::Expr> value_addr_expr = vb.args.at("val_out").out;

    const addr_t vector_obj = expr_addr_to_obj_addr(vector_expr);
    const addr_t value_addr = expr_addr_to_obj_addr(value_addr_expr);

    const std::vector<const Call *> map_puts = vector_borrow->get_future_functions({"map_put"});

    bool is_vector_key = false;
    for (const Call *map_put : map_puts) {
      const call_t &mp = map_put->get_call();

      klee::ref<klee::Expr> map_expr      = mp.args.at("map").expr;
      klee::ref<klee::Expr> key_addr_expr = mp.args.at("key").expr;

      const addr_t map_obj  = expr_addr_to_obj_addr(map_expr);
      const addr_t key_addr = expr_addr_to_obj_addr(key_addr_expr);

      if (map_obj != map) {
        continue;
      }

      if (key_addr == value_addr) {
        is_vector_key = true;
        break;
      }
    }

    if (!is_vector_key) {
      continue;
    }

    return vector_obj;
  }

  panic("Vector key not found");
}

} // namespace

void BDD::visit(BDDVisitor &visitor) const { visitor.visit(this); }

const BDDNode *BDD::get_node_by_id(bdd_node_id_t node_id) const { return root ? root->get_node_by_id(node_id) : nullptr; }

BDDNode *BDD::get_mutable_node_by_id(bdd_node_id_t node_id) { return root ? root->get_mutable_node_by_id(node_id) : nullptr; }

int BDD::get_node_depth(bdd_node_id_t node_id) const {
  int depth = -1;

  if (!root) {
    return depth;
  }

  struct depth_tracker_t : cookie_t {
    int depth;

    depth_tracker_t() : depth(0) {}
    depth_tracker_t(int _depth) : depth(_depth) {}

    std::unique_ptr<cookie_t> clone() const override { return std::make_unique<depth_tracker_t>(depth); }
  };

  root->visit_nodes(
      [node_id, &depth](const BDDNode *node, cookie_t *cookie) {
        depth_tracker_t *depth_tracker = dynamic_cast<depth_tracker_t *>(cookie);

        if (node->get_id() == node_id) {
          depth = depth_tracker->depth;
          return BDDNodeVisitAction::Stop;
        }

        depth_tracker->depth++;
        return BDDNodeVisitAction::Continue;
      },
      std::make_unique<depth_tracker_t>());

  return depth;
}

Symbols BDD::get_generated_symbols(const BDDNode *node) const {
  Symbols symbols;
  symbols.add(device);
  symbols.add(packet_len);
  symbols.add(time);

  while (node) {
    if (node->get_type() == BDDNodeType::Call) {
      const Call *call_node       = dynamic_cast<const Call *>(node);
      const Symbols &more_symbols = call_node->get_local_symbols();
      for (const symbol_t &symbol : more_symbols.get()) {
        if (symbol.base == "packet_chunks") {
          // HACK: this is the only symbol we expect to see multiple times.
          symbol_t packet_symbol = symbol;
          packet_symbol.name     = packet_symbol.name + "_" + std::to_string(node->get_id());
          symbols.add(packet_symbol);
        } else {
          symbols.add(symbol);
        }
      }
    }

    node = node->get_prev();
  }

  return symbols;
}

BDD::BDD(SymbolManager *_symbol_manager) : id(0), root(nullptr), symbol_manager(_symbol_manager) {
  assert(symbol_manager && "Symbol manager cannot be null");
}

BDD::BDD(const call_paths_view_t &call_paths_view) : id(0), symbol_manager(call_paths_view.manager) {
  root = bdd_from_call_paths(call_paths_view, symbol_manager, manager, init, id, base_constraints);

  packet_len = symbol_manager->get_symbol("pkt_len");
  time       = symbol_manager->get_symbol("next_time");

  // Some NFs don't care about the device, so it doesn't show up on the callpaths.
  if (symbol_manager->has_symbol("DEVICE")) {
    device = call_paths_view.manager->get_symbol("DEVICE");
  } else {
    device = call_paths_view.manager->create_symbol("DEVICE", 32);
  }
}

BDD::BDD(const std::filesystem::path &fpath, SymbolManager *_symbol_manager) : id(0), symbol_manager(_symbol_manager) { deserialize(fpath); }

BDD::BDD(const BDD &other)
    : id(other.id), device(other.device), packet_len(other.packet_len), time(other.time), base_constraints(other.base_constraints),
      symbol_manager(other.symbol_manager) {
  for (const Call *init_node : other.init) {
    Call *cloned = dynamic_cast<Call *>(init_node->clone(manager));
    if (!init.empty()) {
      init.back()->set_next(cloned);
      cloned->set_prev(init.back());
    }
    init.push_back(cloned);
  }
  root = other.root->clone(manager, true);
}

BDD::BDD(BDD &&other)
    : id(other.id), device(std::move(other.device)), packet_len(std::move(other.packet_len)), time(std::move(other.time)),
      base_constraints(std::move(other.base_constraints)), init(std::move(other.init)), root(other.root), manager(std::move(other.manager)),
      symbol_manager(std::move(other.symbol_manager)) {
  other.root = nullptr;
}

BDD &BDD::operator=(const BDD &other) {
  if (this == &other)
    return *this;
  id               = other.id;
  device           = other.device;
  packet_len       = other.packet_len;
  time             = other.time;
  base_constraints = other.base_constraints;

  for (const Call *init_node : other.init) {
    Call *cloned = dynamic_cast<Call *>(init_node->clone(manager));
    if (!init.empty()) {
      init.back()->set_next(cloned);
      cloned->set_prev(init.back());
    }
    init.push_back(cloned);
  }

  root           = other.root->clone(manager, true);
  symbol_manager = other.symbol_manager;
  return *this;
}

void BDD::delete_init_node(bdd_node_id_t target_id) {
  auto it = init.begin();
  while (it != init.end()) {
    if ((*it)->get_id() == target_id) {
      Call *node    = *it;
      BDDNode *prev = node->get_mutable_prev();
      BDDNode *next = node->get_mutable_next();

      if (prev) {
        assert(prev->get_type() == BDDNodeType::Call && "Unexpected node type");
        prev->set_next(next);
      }

      if (next) {
        assert(next->get_type() == BDDNodeType::Call && "Unexpected node type");
        next->set_prev(prev);
      }

      it = init.erase(it);
      manager.free_node(node);

      return;
    }

    it++;
  }
}

BDDNode *BDD::delete_non_branch(bdd_node_id_t target_id) { return delete_non_branch(get_mutable_node_by_id(target_id), manager); }

BDDNode *BDD::delete_branch(bdd_node_id_t target_id, BranchDeletionAction branch_deletion_action) {
  return delete_branch(get_mutable_node_by_id(target_id), branch_deletion_action, manager);
}

std::vector<BDDNode *> BDD::delete_until(bdd_node_id_t target_id, const bdd_node_ids_t &stopping_points) {
  BDDNode *target_node = get_mutable_node_by_id(target_id);
  if (target_node == nullptr) {
    panic("Target node not found (id=%lu)", target_id);
  }

  if (target_node->get_prev()) {
    BDDNode *prev = target_node->get_mutable_prev();
    if (prev->get_type() == BDDNodeType::Branch) {
      Branch *prev_branch_node = dynamic_cast<Branch *>(prev);
      assert(prev_branch_node->get_on_true() == target_node || prev_branch_node->get_on_false() == target_node);
      if (prev_branch_node->get_on_true() == target_node) {
        prev_branch_node->set_on_true(nullptr);
      } else {
        prev_branch_node->set_on_false(nullptr);
      }
    } else {
      prev->set_next(nullptr);
    }
  }

  std::vector<BDDNode *> stopping_nodes;
  std::list<BDDNode *> nodes_target_for_deletion{target_node};
  while (!nodes_target_for_deletion.empty()) {
    BDDNode *node = nodes_target_for_deletion.front();
    nodes_target_for_deletion.pop_front();

    if (stopping_points.contains(node->get_id())) {
      stopping_nodes.push_back(node);
      continue;
    }

    if (node->get_type() == BDDNodeType::Branch) {
      Branch *branch_node = dynamic_cast<Branch *>(node);
      BDDNode *on_true    = branch_node->get_mutable_on_true();
      BDDNode *on_false   = branch_node->get_mutable_on_false();

      if (on_true) {
        nodes_target_for_deletion.push_back(on_true);
      }

      if (on_false) {
        nodes_target_for_deletion.push_back(on_false);
      }
    } else {
      BDDNode *next = node->get_mutable_next();
      if (next) {
        nodes_target_for_deletion.push_back(next);
      }
    }

    manager.free_node(node);
  }

  for (BDDNode *stopping_node : stopping_nodes) {
    stopping_node->set_prev(nullptr);
  }

  return stopping_nodes;
}

Branch *BDD::create_new_branch(klee::ref<klee::Expr> condition) {
  Branch *new_branch = new Branch(id++, symbol_manager, condition);
  manager.add_node(new_branch);
  return new_branch;
}

Call *BDD::create_new_call(const call_t &call, const Symbols &generated_symbols) {
  Call *new_call = new Call(id++, symbol_manager, call, generated_symbols);
  manager.add_node(new_call);
  return new_call;
}

BDDNode *BDD::add_cloned_non_branches(bdd_node_id_t target_id, const std::vector<const BDDNode *> &new_nodes) {
  const BDDNode *current = get_node_by_id(target_id);
  assert_or_panic(current, "BDDNode not found");

  BDDNode *new_current = nullptr;

  if (new_nodes.empty()) {
    return new_current;
  }

  const BDDNode *prev = current->get_prev();
  assert_or_panic(prev, "No previous node");

  bdd_node_id_t anchor_id = prev->get_id();
  BDDNode *anchor         = get_mutable_node_by_id(anchor_id);
  BDDNode *anchor_next    = get_mutable_node_by_id(current->get_id());

  bool set_new_current = false;

  for (const BDDNode *new_node : new_nodes) {
    assert(new_node->get_type() != BDDNodeType::Branch && "Unexpected branch node");

    BDDNode *clone = new_node->clone(manager, false);
    clone->recursive_update_ids(id);

    if (!set_new_current) {
      new_current     = clone;
      set_new_current = true;
    }

    switch (anchor->get_type()) {
    case BDDNodeType::Call:
    case BDDNodeType::Route: {
      anchor->set_next(clone);
    } break;
    case BDDNodeType::Branch: {
      Branch *branch = dynamic_cast<Branch *>(anchor);

      const BDDNode *on_true  = branch->get_on_true();
      const BDDNode *on_false = branch->get_on_false();

      assert_or_panic((on_true == anchor_next || on_false == anchor_next), "No connection found");

      if (on_true == anchor_next) {
        branch->set_on_true(clone);
      } else {
        branch->set_on_false(clone);
      }

    } break;
    }

    clone->set_prev(anchor);
    clone->set_next(anchor_next);
    anchor_next->set_prev(clone);
    anchor = clone;
  }

  return new_current;
}

Branch *BDD::add_cloned_branch(bdd_node_id_t target_id, klee::ref<klee::Expr> condition) {
  const BDDNode *current = get_node_by_id(target_id);
  assert(current && "BDDNode not found");

  const BDDNode *prev = current->get_prev();
  assert(prev && "No previous node");

  bdd_node_id_t anchor_id = prev->get_id();
  BDDNode *anchor         = get_mutable_node_by_id(anchor_id);
  BDDNode *anchor_next    = get_mutable_node_by_id(current->get_id());

  klee::ref<klee::Expr> constraint = constraint_from_expr(condition);

  BDDNode *on_true_cond  = anchor_next;
  BDDNode *on_false_cond = anchor_next->clone(manager, true);
  on_false_cond->recursive_update_ids(id);

  Branch *new_branch = create_new_branch(condition);

  new_branch->set_on_true(on_true_cond);
  new_branch->set_on_false(on_false_cond);

  on_true_cond->set_prev(new_branch);
  on_false_cond->set_prev(new_branch);

  switch (anchor->get_type()) {
  case BDDNodeType::Call:
  case BDDNodeType::Route: {
    anchor->set_next(new_branch);
  } break;
  case BDDNodeType::Branch: {
    Branch *branch = dynamic_cast<Branch *>(anchor);

    const BDDNode *on_true  = branch->get_on_true();
    const BDDNode *on_false = branch->get_on_false();

    assert_or_panic((on_true == anchor_next || on_false == anchor_next), "No connection found");

    if (on_true == anchor_next) {
      branch->set_on_true(new_branch);
    } else {
      branch->set_on_false(new_branch);
    }

  } break;
  }

  new_branch->set_prev(anchor);

  return new_branch;
}

Call *BDD::add_new_symbol_generator_function(bdd_node_id_t target_id, const std::string &fn_name, const Symbols &symbols) {
  const BDDNode *current = get_node_by_id(target_id);
  assert_or_panic(current, "BDDNode not found");

  const BDDNode *prev = current->get_prev();
  assert_or_panic(prev, "No previous node");

  const call_t call{
      .function_name = fn_name,
      .extra_vars    = {},
      .args          = {},
      .ret           = {},
  };

  Call *new_node = create_new_call(call, symbols);

  bdd_node_id_t anchor_id = prev->get_id();
  BDDNode *anchor         = get_mutable_node_by_id(anchor_id);
  BDDNode *anchor_next    = get_mutable_node_by_id(current->get_id());

  switch (anchor->get_type()) {
  case BDDNodeType::Call:
  case BDDNodeType::Route: {
    anchor->set_next(new_node);
  } break;
  case BDDNodeType::Branch: {
    Branch *branch = dynamic_cast<Branch *>(anchor);

    const BDDNode *on_true  = branch->get_on_true();
    const BDDNode *on_false = branch->get_on_false();

    assert_or_panic((on_true == anchor_next || on_false == anchor_next), "No connection found");

    if (on_true == anchor_next) {
      branch->set_on_true(new_node);
    } else {
      branch->set_on_false(new_node);
    }

  } break;
  }

  new_node->set_prev(anchor);
  new_node->set_next(anchor_next);
  anchor_next->set_prev(new_node);

  return new_node;
}

bool BDD::get_map_coalescing_objs(addr_t obj, map_coalescing_objs_t &data) const {
  const std::vector<const Call *> index_allocators = root->get_future_functions({"dchain_allocate_new_index"});

  if (index_allocators.empty()) {
    return false;
  }

  const next_t candidates = get_allowed_coalescing_objs(index_allocators, obj);

  if (candidates.size() == 0) {
    return false;
  }

  if (candidates.maps.size() != 1) {
    panic("Expecting a single map");
  }

  assert(candidates.maps.size() == 1 && "Expecting a single map");
  assert(candidates.dchains.size() == 1 && "Expecting a single dchain");

  data.map    = candidates.maps.begin()->obj;
  data.dchain = candidates.dchains.begin()->obj;

  for (const auto &vector : candidates.vectors) {
    data.vectors.insert(vector.obj);
  }

  return true;
}

bool BDD::get_map_coalescing_objs_from_map_op(const Call *map_op, map_coalescing_objs_t &map_objs) const {
  const call_t &call = map_op->get_call();

  addr_t obj;
  if (call.args.find("map") != call.args.end()) {
    obj = expr_addr_to_obj_addr(call.args.at("map").expr);
  } else if (call.args.find("map_out") != call.args.end()) {
    obj = expr_addr_to_obj_addr(call.args.at("map_out").out);
  } else {
    panic("No map argument");
  }

  return get_map_coalescing_objs(obj, map_objs);
}

bool BDD::get_map_coalescing_objs_from_dchain_op(const Call *dchain_op, map_coalescing_objs_t &map_objs) const {
  const call_t &call = dchain_op->get_call();

  addr_t obj;
  if (call.args.find("chain") != call.args.end()) {
    obj = expr_addr_to_obj_addr(call.args.at("chain").expr);
  } else if (call.args.find("chain_out") != call.args.end()) {
    obj = expr_addr_to_obj_addr(call.args.at("chain_out").out);
  } else {
    return false;
  }

  return get_map_coalescing_objs(obj, map_objs);
}

bool BDD::is_index_alloc_on_unsuccessful_map_get(const Call *dchain_allocate_new_index, const map_coalescing_objs_t &map_objs) const {
  assert(dchain_allocate_new_index && "No dchain_allocate_new_index node");

  const call_t &call = dchain_allocate_new_index->get_call();

  if (call.function_name != "dchain_allocate_new_index") {
    return false;
  }

  const BDDNode *map_get = dchain_allocate_new_index;
  while (map_get) {
    if (map_get->get_type() != BDDNodeType::Call) {
      map_get = map_get->get_prev();
      continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(map_get);
    const call_t &mg_call = call_node->get_call();

    if (mg_call.function_name != "map_get") {
      map_get = map_get->get_prev();
      continue;
    }

    klee::ref<klee::Expr> obj = mg_call.args.at("map").expr;
    if (expr_addr_to_obj_addr(obj) != map_objs.map) {
      map_get = map_get->get_prev();
      continue;
    }

    break;
  }

  if (!map_get) {
    return false;
  }

  const symbol_t map_has_this_key       = dynamic_cast<const Call *>(map_get)->get_local_symbol("map_has_this_key");
  const klee::ConstraintSet constraints = get_constraints(dchain_allocate_new_index);

  klee::ref<klee::Expr> found_key =
      solver_toolbox.exprBuilder->Ne(map_has_this_key.expr, solver_toolbox.exprBuilder->Constant(0, map_has_this_key.expr->getWidth()));

  return solver_toolbox.is_expr_always_false(constraints, found_key);
}

bool BDD::is_map_update_with_dchain(const Call *dchain_allocate_new_index, const map_coalescing_objs_t &map_objs,
                                    std::vector<const Call *> &map_puts) const {
  assert(dchain_allocate_new_index && "No dchain_allocate_new_index node");

  const call_t &call = dchain_allocate_new_index->get_call();

  if (call.function_name != "dchain_allocate_new_index") {
    return false;
  }

  const branch_direction_t index_alloc_check = find_branch_checking_index_alloc(dchain_allocate_new_index);
  if (!index_alloc_check.branch) {
    return false;
  }

  klee::ref<klee::Expr> condition           = index_alloc_check.branch->get_condition();
  std::vector<const Call *> future_map_puts = dchain_allocate_new_index->get_future_functions({"map_put"});

  klee::ref<klee::Expr> key;
  klee::ref<klee::Expr> value;

  for (const Call *map_put : future_map_puts) {
    const call_t &mp_call = map_put->get_call();
    assert(mp_call.function_name == "map_put" && "Unexpected function");

    klee::ref<klee::Expr> map_expr = mp_call.args.at("map").expr;
    klee::ref<klee::Expr> mp_key   = mp_call.args.at("key").in;
    klee::ref<klee::Expr> mp_value = mp_call.args.at("value").expr;

    const addr_t map = expr_addr_to_obj_addr(map_expr);

    if (map != map_objs.map) {
      continue;
    }

    if (key.isNull()) {
      key = mp_key;
    } else if (!solver_toolbox.are_exprs_always_equal(key, mp_key)) {
      return false;
    }

    if (value.isNull()) {
      value = mp_value;
    } else if (!solver_toolbox.are_exprs_always_equal(value, mp_value)) {
      return false;
    }

    klee::ConstraintSet constraints = get_constraints(map_put);

    if ((index_alloc_check.direction && !solver_toolbox.is_expr_always_true(constraints, condition)) ||
        (!index_alloc_check.direction && !solver_toolbox.is_expr_always_false(constraints, condition))) {
      return false;
    }

    map_puts.push_back(map_put);
  }

  if (map_puts.empty()) {
    return false;
  }

  return true;
}

bool BDD::is_fwd_pattern_depending_on_lpm(const BDDNode *node, std::vector<const BDDNode *> &fwd_logic) const {
  bool pattern_found = false;
  node->visit_nodes([&fwd_logic, &pattern_found](const BDDNode *future_node) {
    switch (future_node->get_type()) {
    case BDDNodeType::Call: {
      pattern_found = false;
    } break;
    case BDDNodeType::Branch: {
      const Branch *branch                                = dynamic_cast<const Branch *>(future_node);
      const std::unordered_set<std::string> &used_symbols = branch->get_used_symbols();
      if (used_symbols.size() == 1 && (*used_symbols.begin() == "lpm_lookup_match" || *used_symbols.begin() == "lpm_lookup_result")) {
        pattern_found = true;
        fwd_logic.push_back(future_node);
      } else {
        pattern_found = false;
      }
    } break;
    case BDDNodeType::Route: {
      if (pattern_found) {
        fwd_logic.push_back(future_node);
      }
    } break;
    }

    if (pattern_found) {
      return BDDNodeVisitAction::Continue;
    } else {
      return BDDNodeVisitAction::Stop;
    }
  });

  return pattern_found;
}

std::unordered_set<u16> BDD::get_devices() const {
  std::unordered_set<u16> devices;

  if (!root) {
    return devices;
  }

  const klee::ConstraintSet constraints = get_constraints(root);
  for (u16 device_value = 0; device_value < UINT16_MAX; device_value++) {
    const bool valid_device_value = solver_toolbox.is_expr_maybe_true(
        constraints, solver_toolbox.exprBuilder->Eq(device.expr, solver_toolbox.exprBuilder->Constant(device_value, device.expr->getWidth())));
    if (!valid_device_value) {
      break;
    } else {
      devices.insert(device_value);
    }
  }

  return devices;
}

BDD::inspection_report_t BDD::inspect() const {
  if (!root) {
    return {InspectionStatus::MissingRootNode, "Missing root node"};
  }

  for (size_t i = 0; i < init.size(); i++) {
    const Call *init_node = init[i];

    if (!init_node) {
      return {InspectionStatus::HasNullNode, "Has null node (in init group)"};
    }

    if (i < init.size() - 1) {
      if (!init_node->get_next()) {
        return {InspectionStatus::DanglingInitNode, "Init node " + std::to_string(init_node->get_id()) + " is not connected"};
      }

      if (init_node->get_next()->get_prev() != init_node) {
        return {InspectionStatus::BrokenLink, "Init node " + std::to_string(init_node->get_id()) + " has invalid link"};
      }
    }
  }

  inspection_report_t report                                 = {InspectionStatus::Ok, "Ok"};
  const std::unordered_set<std::string> symbols_always_known = {"DEVICE", "pkt_len", "next_time", "packet_chunks"};
  std::unordered_set<const BDDNode *> visited_nodes;

  root->visit_nodes([&](const BDDNode *node) {
    // Check that there are no nodes with incompatible constraints.
    // Unfortunately we can't fail this step and report back in a neat and clean way, as Klee will just fail an assertion internally.
    // So we just run through all nodes and get their constraints to trigger any potential internal errors.
    get_constraints(node);

    if (!manager.has_node(node)) {
      report = {InspectionStatus::UnmanagedNode, "Unmanaged BDDNode " + std::to_string(node->get_id())};
      return BDDNodeVisitAction::Stop;
    }

    if (visited_nodes.find(node) != visited_nodes.end()) {
      report = {InspectionStatus::HasCycle, "Has cycle in the BDD"};
      return BDDNodeVisitAction::Stop;
    }

    visited_nodes.insert(node);

    if (!node) {
      report = {InspectionStatus::HasNullNode, "Has null node"};
      return BDDNodeVisitAction::Stop;
    }

    const Symbols used_symbols      = node->get_used_symbols();
    const Symbols available_symbols = node->get_prev_symbols();

    for (const symbol_t &used_symbol : used_symbols.get()) {
      if (symbols_always_known.find(used_symbol.name) != symbols_always_known.end()) {
        continue;
      }

      if (!available_symbols.has(used_symbol.name)) {
        report = {InspectionStatus::MissingSymbol, "BDDNode " + std::to_string(node->get_id()) + " uses unavailable symbol " + used_symbol.name};
        return BDDNodeVisitAction::Stop;
      }
    }

    switch (node->get_type()) {
    case BDDNodeType::Branch: {
      const Branch *branch    = dynamic_cast<const Branch *>(node);
      const BDDNode *on_true  = branch->get_on_true();
      const BDDNode *on_false = branch->get_on_false();

      if (!on_true) {
        report = {InspectionStatus::BranchWithoutChildren, "Branch node " + std::to_string(node->get_id()) + " without on true side"};
        return BDDNodeVisitAction::Stop;
      }

      if (!on_false) {
        report = {InspectionStatus::BranchWithoutChildren, "Branch node " + std::to_string(node->get_id()) + " without on false side"};
        return BDDNodeVisitAction::Stop;
      }

      if (on_true->get_prev() != node) {
        report = {InspectionStatus::BrokenLink, "Branch node " + std::to_string(node->get_id()) + " on true side has invalid link"};
        return BDDNodeVisitAction::Stop;
      }

      if (on_false->get_prev() != node) {
        report = {InspectionStatus::BrokenLink, "Branch node " + std::to_string(node->get_id()) + " on false side has invalid link"};
        return BDDNodeVisitAction::Stop;
      }
    } break;
    case BDDNodeType::Call: {
      if (node->get_next() && node->get_next()->get_prev() != node) {
        report = {InspectionStatus::BrokenLink, "Call node " + std::to_string(node->get_id()) + " has invalid link"};
        return BDDNodeVisitAction::Stop;
      }
    } break;

    case BDDNodeType::Route: {
      if (node->get_next() && node->get_next()->get_prev() != node) {
        report = {InspectionStatus::BrokenLink, "Route node " + std::to_string(node->get_id()) + " has invalid link"};
        return BDDNodeVisitAction::Stop;
      }
    } break;
    }

    return BDDNodeVisitAction::Continue;
  });

  return report;
}

void BDD::assert_inspection() const {
  const BDD::inspection_report_t bdd_inspection_report = inspect();
  if (bdd_inspection_report.status != BDD::InspectionStatus::Ok) {
    const std::filesystem::path bad_bdd_path{"bad_bdd.bdd"};
    const std::filesystem::path bad_bdd_dot_path{"bad_bdd.dot"};
    serialize(bad_bdd_path);
    BDDViz::dump_to_file(this, bad_bdd_dot_path);
    panic("BDD inspection failed: %s.\n"
          "Dumping for analysis: %s (%s)\n",
          bdd_inspection_report.message.c_str(), bad_bdd_path.c_str(), bad_bdd_dot_path.c_str());
  }
}

void BDD::delete_vector_key_operations(addr_t map) {
  std::unordered_set<const BDDNode *> candidates;
  Symbols key_symbols;

  const addr_t vector_key = get_vector_obj_storing_map_key(this, map);

  root->visit_nodes([vector_key, &candidates, &key_symbols](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    if (call.function_name != "vector_borrow" && call.function_name != "vector_return") {
      return BDDNodeVisitAction::Continue;
    }

    klee::ref<klee::Expr> obj_expr = call.args.at("vector").expr;
    const addr_t obj               = expr_addr_to_obj_addr(obj_expr);

    if (obj != vector_key) {
      return BDDNodeVisitAction::Continue;
    }

    if (call.function_name == "vector_borrow") {
      key_symbols.add(call_node->get_local_symbols());
    }

    candidates.insert(node);

    return BDDNodeVisitAction::Continue;
  });

  bool used = false;
  root->visit_nodes([&used, &candidates, &key_symbols](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    if (candidates.find(node) != candidates.end()) {
      return BDDNodeVisitAction::Continue;
    }

    const Symbols symbols = node->get_used_symbols();
    if (!symbols.intersect(key_symbols).empty()) {
      used = true;
      return BDDNodeVisitAction::Stop;
    }

    return BDDNodeVisitAction::Continue;
  });

  if (used) {
    return;
  }

  for (const BDDNode *node : candidates) {
    delete_non_branch(node->get_id());
  }

  for (const Call *call : init) {
    if (call->get_call().function_name != "vector_allocate") {
      continue;
    }

    klee::ref<klee::Expr> obj_expr = call->get_call().args.at("vector_out").out;
    const addr_t obj               = expr_addr_to_obj_addr(obj_expr);

    if (obj != vector_key) {
      continue;
    }

    delete_init_node(call->get_id());
    break;
  }

  if (dbg_mode_active) {
    const BDD::inspection_report_t report = inspect();
    if (report.status != BDD::InspectionStatus::Ok) {
      panic("BDD inspection failed: %s", report.message.c_str());
    }
  }
}

BDDNode *BDD::delete_non_branch(BDDNode *anchor_next, BDDNodeManager &manager) {
  assert(anchor_next && "BDDNode not found");
  assert(anchor_next->get_type() != BDDNodeType::Branch && "Unexpected branch node");

  BDDNode *anchor = anchor_next->get_mutable_prev();
  assert(anchor && "No previous node");

  BDDNode *new_current = anchor_next->get_mutable_next();

  switch (anchor->get_type()) {
  case BDDNodeType::Call:
  case BDDNodeType::Route: {
    anchor->set_next(new_current);
  } break;
  case BDDNodeType::Branch: {
    Branch *branch = dynamic_cast<Branch *>(anchor);

    const BDDNode *on_true  = branch->get_on_true();
    const BDDNode *on_false = branch->get_on_false();

    assert_or_panic((on_true == anchor_next || on_false == anchor_next), "No connection");

    if (on_true == anchor_next) {
      branch->set_on_true(new_current);
    } else {
      branch->set_on_false(new_current);
    }

  } break;
  }

  if (new_current) {
    new_current->set_prev(anchor);
  }

  manager.free_node(anchor_next);

  return new_current;
}

BDDNode *BDD::delete_branch(BDDNode *target, BranchDeletionAction branch_deletion_action, BDDNodeManager &manager) {
  assert(target && "BDDNode not found");
  assert(target->get_type() == BDDNodeType::Branch && "Unexpected branch node");

  BDDNode *anchor = target->get_mutable_prev();
  assert(anchor && "No previous node");

  Branch *anchor_next = dynamic_cast<Branch *>(target);

  BDDNode *target_on_true  = anchor_next->get_mutable_on_true();
  BDDNode *target_on_false = anchor_next->get_mutable_on_false();

  BDDNode *new_current = nullptr;

  switch (branch_deletion_action) {
  case BranchDeletionAction::KeepOnTrue: {
    new_current = target_on_true;
    target_on_false->recursive_free_children(manager);
    manager.free_node(target_on_false);
  } break;
  case BranchDeletionAction::KeepOnFalse: {
    new_current = target_on_false;
    target_on_true->recursive_free_children(manager);
    manager.free_node(target_on_true);
  } break;
  case BranchDeletionAction::DeleteBoth: {
    new_current = nullptr;
    target_on_false->recursive_free_children(manager);
    target_on_true->recursive_free_children(manager);
    manager.free_node(target_on_true);
    manager.free_node(target_on_false);
  } break;
  }

  switch (anchor->get_type()) {
  case BDDNodeType::Call:
  case BDDNodeType::Route: {
    anchor->set_next(new_current);
  } break;
  case BDDNodeType::Branch: {
    Branch *branch = dynamic_cast<Branch *>(anchor);

    const BDDNode *on_true  = branch->get_on_true();
    const BDDNode *on_false = branch->get_on_false();

    assert_or_panic((on_true == anchor_next || on_false == anchor_next), "No connection");

    if (on_true == anchor_next) {
      branch->set_on_true(new_current);
    } else {
      branch->set_on_false(new_current);
    }

  } break;
  }

  if (new_current) {
    new_current->set_prev(anchor);
  }

  manager.free_node(anchor_next);

  return new_current;
}

klee::ConstraintSet BDD::get_constraints(const BDDNode *node) const {
  assert(node && "BDDNode cannot be null");
  klee::ConstraintSet constraints = base_constraints;
  for (klee::ref<klee::Expr> constraint : node->get_ordered_branch_constraints()) {
    klee::ConstraintManager(constraints).addConstraint(constraint);
  }
  // Unrolled arithmetic keeps its meaning: unrolled == a <op> b (see Unroll.h).
  for (const BDDNode *prev = node; prev; prev = prev->get_prev()) {
    if (prev->get_type() != BDDNodeType::Call) {
      continue;
    }
    const call_t &call = dynamic_cast<const Call *>(prev)->get_call();
    if (is_unrolled_op(call)) {
      klee::ConstraintManager(constraints).addConstraint(solver_toolbox.exprBuilder->Eq(call.ret, unrolled_op_value(call)));
    }
  }
  return constraints;
}

branch_direction_t BDD::find_branch_checking_index_alloc(const Call *dchain_allocate_new_index, const BDDNode *start) const {
  assert_or_panic(dchain_allocate_new_index, "dchain_allocate_new_index cannot be null");
  assert_or_panic(start, "start cannot be null");

  branch_direction_t index_alloc_check;

  const call_t &call = dchain_allocate_new_index->get_call();
  if (call.function_name != "dchain_allocate_new_index") {
    return index_alloc_check;
  }

  const symbol_t not_out_of_space = dchain_allocate_new_index->get_local_symbol("not_out_of_space");

  start->visit_nodes([&not_out_of_space, &index_alloc_check](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Branch) {
      return BDDNodeVisitAction::Continue;
    }

    const Branch *branch                       = dynamic_cast<const Branch *>(node);
    const klee::ref<klee::Expr> condition      = branch->get_condition();
    const std::unordered_set<std::string> used = symbol_t::get_symbols_names(condition);

    for (const std::string &name : used) {
      if (name != not_out_of_space.name) {
        return BDDNodeVisitAction::Continue;
      }
    }

    index_alloc_check.branch = branch;
    return BDDNodeVisitAction::Stop;
  });

  if (index_alloc_check.branch) {
    klee::ref<klee::Expr> success_condition =
        solver_toolbox.exprBuilder->Ne(not_out_of_space.expr, solver_toolbox.exprBuilder->Constant(0, not_out_of_space.expr->getWidth()));

    const BDDNode *on_true  = index_alloc_check.branch->get_on_true();
    const BDDNode *on_false = index_alloc_check.branch->get_on_false();

    assert_or_panic(on_true, "No on_true");
    assert_or_panic(on_false, "No on_false");

    const bool success_on_true  = solver_toolbox.is_expr_always_true(get_constraints(on_true), success_condition);
    const bool success_on_false = solver_toolbox.is_expr_always_true(get_constraints(on_false), success_condition);

    assert_or_panic((success_on_true || success_on_false), "No branch side is successful");
    assert_or_panic((success_on_true ^ success_on_false), "Both branch sides have the same success condition");

    index_alloc_check.direction = success_on_true;
  }

  return index_alloc_check;
}

branch_direction_t BDD::find_branch_checking_index_alloc(const Call *dchain_allocate_new_index) const {
  return find_branch_checking_index_alloc(dchain_allocate_new_index, dchain_allocate_new_index);
}

bool BDD::is_map_get_followed_by_map_puts_on_miss(const Call *map_get, std::vector<const Call *> &map_puts) const {
  assert_or_panic(map_get, "map_get cannot be null");
  const call_t &mg_call = map_get->get_call();

  if (mg_call.function_name != "map_get") {
    return false;
  }

  klee::ref<klee::Expr> obj_expr = mg_call.args.at("map").expr;
  klee::ref<klee::Expr> key      = mg_call.args.at("key").in;

  const addr_t obj                = expr_addr_to_obj_addr(obj_expr);
  const symbol_t map_has_this_key = map_get->get_local_symbol("map_has_this_key");

  klee::ref<klee::Expr> failed_map_get =
      solver_toolbox.exprBuilder->Eq(map_has_this_key.expr, solver_toolbox.exprBuilder->Constant(0, map_has_this_key.expr->getWidth()));

  std::vector<const Call *> future_map_puts = map_get->get_future_functions({"map_put"});

  klee::ref<klee::Expr> value;
  for (const Call *map_put : future_map_puts) {
    const call_t &mp_call = map_put->get_call();
    assert(mp_call.function_name == "map_put" && "Unexpected function");

    klee::ref<klee::Expr> map_expr = mp_call.args.at("map").expr;
    klee::ref<klee::Expr> mp_key   = mp_call.args.at("key").in;
    klee::ref<klee::Expr> mp_value = mp_call.args.at("value").expr;

    const addr_t map = expr_addr_to_obj_addr(map_expr);

    if (map != obj) {
      continue;
    }

    if (!solver_toolbox.are_exprs_always_equal(key, mp_key)) {
      return false;
    }

    if (value.isNull()) {
      value = mp_value;
    } else if (!solver_toolbox.are_exprs_always_equal(value, mp_value)) {
      return false;
    }

    const klee::ConstraintSet map_put_constraints = get_constraints(map_put);
    if (!solver_toolbox.is_expr_always_true(map_put_constraints, failed_map_get)) {
      // Found map_put that happens even if map_get was successful.
      return false;
    }

    map_puts.push_back(map_put);
  }

  if (map_puts.empty()) {
    return false;
  }

  return true;
}

bool BDD::is_map_get_and_branch_checking_success(const Call *map_get, const BDDNode *branch_checking_map_get_success,
                                                 branch_direction_t &branch_direction) const {
  if (map_get == nullptr || branch_checking_map_get_success == nullptr) {
    return false;
  }

  if (map_get->get_call().function_name != "map_get") {
    return false;
  }

  const symbol_t map_has_this_key = map_get->get_local_symbol("map_has_this_key");

  if (branch_checking_map_get_success->get_type() != BDDNodeType::Branch) {
    return false;
  }

  const Branch *branch            = dynamic_cast<const Branch *>(branch_checking_map_get_success);
  klee::ref<klee::Expr> condition = branch->get_condition();

  const bool is_success_condition = solver_toolbox.are_exprs_always_equal(
      condition, solver_toolbox.exprBuilder->Ne(map_has_this_key.expr, solver_toolbox.exprBuilder->Constant(0, map_has_this_key.expr->getWidth())));
  const bool is_failure_condition = solver_toolbox.are_exprs_always_equal(
      condition, solver_toolbox.exprBuilder->Eq(map_has_this_key.expr, solver_toolbox.exprBuilder->Constant(0, map_has_this_key.expr->getWidth())));

  if (!is_success_condition && !is_failure_condition) {
    return false;
  }

  branch_direction.branch    = branch;
  branch_direction.direction = is_success_condition;

  return true;
}

bool BDD::is_tb_tracing_check_followed_by_update_on_true(const Call *tb_is_tracing, const Call *&tb_update_and_check) const {
  assert_or_panic(tb_is_tracing, "tb_is_tracing cannot be null");
  const call_t &is_tracing_call = tb_is_tracing->get_call();

  if (is_tracing_call.function_name != "tb_is_tracing") {
    return false;
  }

  klee::ref<klee::Expr> tb = is_tracing_call.args.at("tb").expr;
  klee::ref<klee::Expr> is_tracing_condition =
      solver_toolbox.exprBuilder->Ne(is_tracing_call.ret, solver_toolbox.exprBuilder->Constant(0, is_tracing_call.ret->getWidth()));

  const std::vector<const Call *> tb_update_and_checks = tb_is_tracing->get_future_functions({"tb_update_and_check"});

  tb_update_and_check = nullptr;
  for (const Call *candidate : tb_update_and_checks) {
    klee::ref<klee::Expr> candidate_tb = candidate->get_call().args.at("tb").expr;
    if (!solver_toolbox.are_exprs_always_equal(tb, candidate_tb)) {
      continue;
    }

    const klee::ConstraintSet candidate_constraints = get_constraints(candidate);
    if (!solver_toolbox.is_expr_always_true(candidate_constraints, is_tracing_condition)) {
      continue;
    }

    tb_update_and_check = candidate;
    break;
  }

  return tb_update_and_check != nullptr;
}

bool BDD::is_dchain_used_exclusively_for_linking_maps_with_vectors(addr_t dchain) const {
  std::vector<const Call *> dchain_allocate_new_index_nodes;
  root->visit_nodes([&dchain_allocate_new_index_nodes, dchain](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    if (call.function_name != "dchain_allocate_new_index") {
      return BDDNodeVisitAction::Continue;
    }

    klee::ref<klee::Expr> chain = call.args.at("chain").expr;
    const addr_t obj            = expr_addr_to_obj_addr(chain);

    if (obj != dchain) {
      return BDDNodeVisitAction::Continue;
    }

    dchain_allocate_new_index_nodes.push_back(call_node);
    return BDDNodeVisitAction::Stop;
  });

  bool result = true;
  for (const Call *dchain_allocate_new_index : dchain_allocate_new_index_nodes) {
    if (!dchain_allocate_new_index->get_next()) {
      continue;
    }

    const symbol_t index_out = dchain_allocate_new_index->get_local_symbol("new_index");

    auto expr_uses_dchain_index = [index_out](klee::ref<klee::Expr> expr) {
      const std::unordered_set<std::string> symbols = symbol_t::get_symbols_names(expr);
      return symbols.find(index_out.name) != symbols.end();
    };

    dchain_allocate_new_index->get_next()->visit_nodes([&result, expr_uses_dchain_index](const BDDNode *node) {
      switch (node->get_type()) {
      case BDDNodeType::Branch: {
        const Branch *branch_node       = dynamic_cast<const Branch *>(node);
        klee::ref<klee::Expr> condition = branch_node->get_condition();

        if (expr_uses_dchain_index(condition)) {
          result = false;
          return BDDNodeVisitAction::Stop;
        }
      } break;
      case BDDNodeType::Call: {
        const Call *call_node = dynamic_cast<const Call *>(node);
        const call_t &call    = call_node->get_call();

        for (const auto &[arg_name, arg] : call.args) {
          if ((call.function_name == "map_get" && arg_name == "value") || (call.function_name == "map_put" && arg_name == "value") ||
              (call.function_name == "vector_borrow" && arg_name == "index") || (call.function_name == "vector_return" && arg_name == "index")) {
            continue;
          }

          if (expr_uses_dchain_index(arg.expr)) {
            result = false;
            return BDDNodeVisitAction::Stop;
          }

          if (expr_uses_dchain_index(arg.in)) {
            result = false;
            return BDDNodeVisitAction::Stop;
          }
        }
      } break;
      case BDDNodeType::Route: {
        const Route *route_node = dynamic_cast<const Route *>(node);
        if (route_node->get_operation() == RouteOp::Forward && expr_uses_dchain_index(route_node->get_dst_device())) {
          result = false;
          return BDDNodeVisitAction::Stop;
        }
      } break;
      }

      return BDDNodeVisitAction::Continue;
    });
  }

  return result;
}

bool BDD::are_subtrees_equal(const BDDNode *n0, const BDDNode *n1) const {
  std::list<const BDDNode *> n0_nodes{n0};
  std::list<const BDDNode *> n1_nodes{n1};

  while (!n0_nodes.empty()) {
    n0 = n0_nodes.front();
    n0_nodes.pop_front();

    n1 = n1_nodes.front();
    n1_nodes.pop_front();

    if (!n0->equals(n1)) {
      return false;
    }

    if (n0->get_type() == BDDNodeType::Branch) {
      const Branch *b0 = dynamic_cast<const Branch *>(n0);
      const Branch *b1 = dynamic_cast<const Branch *>(n1);

      if ((b0->get_on_true() && !b1->get_on_true()) || (!b0->get_on_true() && b1->get_on_true())) {
        return false;
      }

      if ((b0->get_on_false() && !b1->get_on_false()) || (!b0->get_on_false() && b1->get_on_false())) {
        return false;
      }

      n0_nodes.push_back(b0->get_on_true());
      n0_nodes.push_back(b0->get_on_false());

      n1_nodes.push_back(b1->get_on_true());
      n1_nodes.push_back(b1->get_on_false());
    } else {
      if ((n0->get_next() && !n1->get_next()) || (!n0->get_next() && n1->get_next())) {
        return false;
      }

      if (n0->get_next() && n1->get_next()) {
        n0_nodes.push_back(n0->get_next());
        n1_nodes.push_back(n1->get_next());
      }
    }
  }

  return true;
}

std::ostream &operator<<(std::ostream &os, const BDD::inspection_report_t &report) {
  os << "report{status=";
  switch (report.status) {
  case BDD::InspectionStatus::Ok:
    os << "Ok";
    break;
  case BDD::InspectionStatus::MissingRootNode:
    os << "MissingRootNode";
    break;
  case BDD::InspectionStatus::HasNullNode:
    os << "HasNullNode";
    break;
  case BDD::InspectionStatus::BranchWithoutChildren:
    os << "BranchWithoutChildren";
    break;
  case BDD::InspectionStatus::BrokenLink:
    os << "BrokenLink";
    break;
  case BDD::InspectionStatus::MissingSymbol:
    os << "MissingSymbol";
    break;
  case BDD::InspectionStatus::DanglingInitNode:
    os << "DanglingInitNode";
    break;
  case BDD::InspectionStatus::HasCycle:
    os << "HasCycle";
    break;
  case BDD::InspectionStatus::UnmanagedNode:
    os << "UnmanagedNode";
    break;
  }
  os << ", msg=" << report.message << "}";
  return os;
}

std::unordered_set<u16> BDD::get_candidate_fwd_devs(const Route *route) const {
  std::unordered_set<u16> candidate_devs;

  switch (route->get_operation()) {
  case RouteOp::Drop: {
  } break;
  case RouteOp::Broadcast: {
    candidate_devs = get_devices();
  } break;
  case RouteOp::Forward: {
    klee::ref<klee::Expr> dst_dev         = route->get_dst_device();
    const klee::ConstraintSet constraints = get_constraints(route);

    const std::unordered_set<u16> devs = get_devices();
    for (const u16 dev : devs) {
      klee::ref<klee::Expr> is_valid_candidate =
          solver_toolbox.exprBuilder->Eq(dst_dev, solver_toolbox.exprBuilder->Constant(dev, dst_dev->getWidth()));
      if (solver_toolbox.is_expr_maybe_true(constraints, is_valid_candidate)) {
        candidate_devs.insert(dev);
      }
    }
  } break;
  }

  return candidate_devs;
}

std::vector<branch_direction_t> BDD::find_all_branches_checking_index_alloc(addr_t dchain_obj) const {
  std::vector<branch_direction_t> target_branches;

  root->visit_nodes([&target_branches, dchain_obj, this](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    if (call.function_name != "dchain_allocate_new_index") {
      return BDDNodeVisitAction::Continue;
    }

    klee::ref<klee::Expr> chain = call.args.at("chain").expr;
    const addr_t obj            = expr_addr_to_obj_addr(chain);

    if (obj != dchain_obj) {
      return BDDNodeVisitAction::Continue;
    }

    const branch_direction_t index_alloc_check = find_branch_checking_index_alloc(call_node);
    if (index_alloc_check.branch) {
      target_branches.push_back(index_alloc_check);
    }

    return BDDNodeVisitAction::Continue;
  });

  return target_branches;
}

std::vector<BDD::vector_values_t> BDD::get_vector_values_from_map_op(const BDDNode *map_op) const {
  std::vector<vector_values_t> values;

  if (!map_op || map_op->get_type() != BDDNodeType::Call) {
    return values;
  }

  const Call *call_node = dynamic_cast<const Call *>(map_op);
  const call_t &call    = call_node->get_call();

  if (call.function_name != "map_get" && call.function_name != "map_put") {
    return values;
  }

  klee::ref<klee::Expr> index = call.function_name == "map_get" ? call.args.at("value_out").out : call.args.at("value").expr;

  for (const Call *vector_borrow : map_op->get_future_functions({"vector_borrow"})) {
    const call_t &vb_call = vector_borrow->get_call();
    if (vb_call.function_name != "vector_borrow") {
      continue;
    }

    klee::ref<klee::Expr> vb_index = vb_call.args.at("index").expr;
    if (!solver_toolbox.are_exprs_always_equal(index, vb_index)) {
      continue;
    }

    const symbol_t vb_value = vector_borrow->get_local_symbol("vector_data");

    const std::vector<const LibBDD::Call *> vector_returns = vector_borrow->get_vector_returns_from_borrow();
    for (const LibBDD::Call *vector_return : vector_returns) {
      const call_t &vr_call          = vector_return->get_call();
      klee::ref<klee::Expr> vr_value = vr_call.args.at("value").in;
      vector_values_t vector_values  = {
           .borrowed = vb_value.expr,
           .returned = vr_value,
      };
      values.push_back(vector_values);
    }
  }

  return values;
}

BDDNode *BDD::delete_constraints(const klee::ConstraintSet &target_constraints) {
  BDDNode *target_node_for_deletion = nullptr;

  BDDNode *node = root;
  while (node) {
    if (node->get_type() != BDDNodeType::Branch) {
      node = node->get_mutable_next();
      continue;
    }

    Branch *branch                        = dynamic_cast<Branch *>(node);
    const klee::ref<klee::Expr> condition = branch->get_condition();

    const bool always_true  = solver_toolbox.is_expr_always_true(target_constraints, condition);
    const bool always_false = solver_toolbox.is_expr_always_false(target_constraints, condition);

    if (!always_true && !always_false) {
      break;
    }

    if (always_true) {
      target_node_for_deletion = branch->get_mutable_on_true();
    } else {
      target_node_for_deletion = branch->get_mutable_on_false();
    }

    node = target_node_for_deletion;
  }

  if (!target_node_for_deletion) {
    return nullptr;
  }

  return delete_non_branch(target_node_for_deletion, manager);
}

symbol_t BDD::get_reordering_barrier_symbol() const {
  const std::string symbol_preventing_reordering_name = "__BDD_REORDERING_BARRIER__";
  if (symbol_manager->has_symbol(symbol_preventing_reordering_name)) {
    return symbol_manager->get_symbol(symbol_preventing_reordering_name);
  }
  return symbol_manager->create_symbol(symbol_preventing_reordering_name, 32);
}

std::vector<const Call *> BDD::get_map_gets(addr_t map) const {
  std::vector<const Call *> map_gets;

  for (const Call *map_get : root->get_future_functions({"map_get"})) {
    const call_t &mg_call = map_get->get_call();
    assert(mg_call.function_name == "map_get" && "Unexpected function");

    klee::ref<klee::Expr> map_expr = mg_call.args.at("map").expr;
    const addr_t obj               = expr_addr_to_obj_addr(map_expr);

    if (obj != map) {
      continue;
    }

    map_gets.push_back(map_get);
  }

  return map_gets;
}

} // namespace LibBDD