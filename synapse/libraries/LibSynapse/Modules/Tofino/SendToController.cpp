#include <LibSynapse/Modules/Tofino/SendToController.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterLookup.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterModify.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Visualizers/EPVisualizer.h>
#include <LibSynapse/Modules/Controller/ParseHeader.h>
#include <LibSynapse/Modules/Controller/If.h>
#include <LibSynapse/Modules/Controller/Then.h>
#include <LibSynapse/Modules/Controller/Else.h>
#include <LibSynapse/Modules/Controller/AbortTransaction.h>
#include <LibSynapse/Modules/Controller/DataplaneMapTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneLPMLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneCacheTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneDecisionTreePredict.h>
#include <LibSynapse/Modules/Controller/DnsGetResponse.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableAllocate.h>
#include <LibSynapse/Modules/Controller/DataplaneMapSetTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneGuardedMapTableGuardCheck.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorTableLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneVectorRegisterLookup.h>
#include <LibSynapse/Modules/Controller/DataplaneDchainTableIsIndexAllocated.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableRead.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableIsIndexAllocated.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedSetRead.h>
#include <LibSynapse/Modules/Controller/DataplaneHHTableRead.h>
#include <LibSynapse/Modules/Controller/DataplaneMeterIsTracing.h>
#include <LibSynapse/Modules/Tofino/DnsGetResponse.h>
#include <LibSynapse/Modules/Tofino/ParserExtraction.h>
#include <LibSynapse/Modules/Tofino/If.h>
#include <LibSynapse/Modules/Tofino/MapTableLookup.h>
#include <LibSynapse/Modules/Tofino/MapSetTableLookup.h>
#include <LibSynapse/Modules/Tofino/GuardedMapTableLookup.h>
#include <LibSynapse/Modules/Tofino/GuardedMapTableGuardCheck.h>
#include <LibSynapse/Modules/Tofino/VectorTableLookup.h>
#include <LibSynapse/Modules/Tofino/DchainTableLookup.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedTableRead.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedTableReadInsert.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedTableInsert.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedTableIsIndexAllocated.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedSetRead.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedSetReadInsert.h>
#include <LibSynapse/Modules/Tofino/FCFSCachedSetInsert.h>
#include <LibSynapse/Modules/Tofino/HHTableRead.h>
#include <LibSynapse/Modules/Tofino/MeterUpdate.h>
#include <LibSynapse/Modules/Tofino/ModifyHeader.h>
#include <LibSynapse/Modules/Tofino/LPMLookup.h>
#include <LibSynapse/Modules/Tofino/CacheTableLookup.h>
#include <LibSynapse/Modules/Tofino/DecisionTreePredict.h>

#include <LibBDD/Visitors/BDDVisualizer.h>
#include <LibBDD/Config.h>
#include <LibBDD/Functions.h>

namespace LibSynapse {
namespace Tofino {

namespace {
// Past an egress crossing the plan is in the other pipeline, where there is no fwd_op, no
// build_cpu_hdr and no way to choose a port.
bool past_egress_crossing_stc(const EPNode *node) {
  for (const EPNode *prev = node; prev; prev = prev->get_prev()) {
    const Module *module = prev->get_module();
    if (!module || module->get_target() != TargetType::Tofino) {
      return false;
    }
    if (module->get_type() == ModuleType::Tofino_SendToEgress) {
      return true;
    }
    if (module->get_type() == ModuleType::Tofino_Recirculate) {
      return false;
    }
  }
  return false;
}
} // namespace

using LibBDD::Call;
using LibBDD::call_t;

namespace {
std::unique_ptr<BDD> replicate_hdr_parsing_ops(const EP *ep, const BDDNode *node, const BDDNode *&next) {
  std::list<const Call *> prev_borrows = node->get_prev_functions({"packet_borrow_next_chunk"}, ep->get_target_roots(ep->get_active_target()));
  std::list<const Call *> prev_returns = node->get_prev_functions({"packet_return_chunk"}, ep->get_target_roots(ep->get_active_target()));

  std::vector<const BDDNode *> hdr_parsing_ops;
  hdr_parsing_ops.insert(hdr_parsing_ops.end(), prev_borrows.begin(), prev_borrows.end());
  hdr_parsing_ops.insert(hdr_parsing_ops.end(), prev_returns.begin(), prev_returns.end());

  if (hdr_parsing_ops.empty()) {
    return nullptr;
  }

  const BDD *old_bdd = ep->get_bdd();

  std::unique_ptr<BDD> new_bdd = std::make_unique<BDD>(*old_bdd);
  new_bdd->add_cloned_non_branches(node->get_id(), hdr_parsing_ops);

  if (node->get_id() == next->get_id()) {
    next = new_bdd->get_node_by_id(node->get_id());
  }

  return new_bdd;
}

bool has_min_max_not_computed_yet(const TNA &tna, const EPNode *leaf) {
  std::unordered_set<LibBDD::bdd_node_id_t> implemented_after;
  for (const EPNode *ep_node = leaf; ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    if (!module || !module->get_node()) {
      continue;
    }
    if (module->get_type() == ModuleType::Tofino_Ignore) {
      const Call *vector_return = TofinoModuleFactory::get_vector_return_computing_min_max(tna, module->get_node());
      if (vector_return && !implemented_after.contains(vector_return->get_id())) {
        return true;
      }
    }
    implemented_after.insert(module->get_node()->get_id());
  }
  return false;
}

bool is_cell_read_on_switch_and_written_by_controller(const Module *module, const BDDNode *controller_start) {
  const VectorRegisterLookup *lookup = dynamic_cast<const VectorRegisterLookup *>(module);
  // A cell the switch only compared never left it: there is no value to read again.
  return lookup && !lookup->get_compared() && controller_start->is_vector_written_in_subtree(lookup->get_obj());
}

struct cached_insert_t {
  addr_t obj;
  symbol_t success;
};

std::optional<cached_insert_t> get_cached_insert(const Module *module) {
  if (const FCFSCachedTableReadInsert *read_insert = dynamic_cast<const FCFSCachedTableReadInsert *>(module)) {
    return cached_insert_t{read_insert->get_obj(), read_insert->get_cached_insert_success()};
  }
  if (const FCFSCachedTableInsert *insert = dynamic_cast<const FCFSCachedTableInsert *>(module)) {
    return cached_insert_t{insert->get_obj(), insert->get_success()};
  }
  if (const FCFSCachedSetReadInsert *read_insert = dynamic_cast<const FCFSCachedSetReadInsert *>(module)) {
    return cached_insert_t{read_insert->get_obj(), read_insert->get_cached_insert_success()};
  }
  if (const FCFSCachedSetInsert *insert = dynamic_cast<const FCFSCachedSetInsert *>(module)) {
    return cached_insert_t{insert->get_obj(), insert->get_success()};
  }
  return std::nullopt;
}

std::unordered_set<addr_t> get_objs_with_successful_cached_insert_on_path(const EPNode *leaf, const SymbolManager *symbol_manager) {
  Symbols symbols_in_conditions_held;
  std::vector<cached_insert_t> cached_inserts;
  const EPNode *child = nullptr;
  for (const EPNode *node = leaf; node; child = node, node = node->get_prev()) {
    const If *if_module = dynamic_cast<const If *>(node->get_module());
    if (if_module && child && node->get_children().front() == child) {
      symbols_in_conditions_held.add(symbol_manager->get_symbols_from_expr(if_module->get_original_condition()));
    }
    if (const std::optional<cached_insert_t> cached_insert = get_cached_insert(node->get_module())) {
      cached_inserts.push_back(*cached_insert);
    }
  }

  std::unordered_set<addr_t> objs;
  for (const cached_insert_t &cached_insert : cached_inserts) {
    if (symbols_in_conditions_held.has(cached_insert.success.name)) {
      objs.insert(cached_insert.obj);
    }
  }
  return objs;
}

} // namespace

bool SendToControllerFactory::is_forced_hand_off(const BDDNode *node) {
  return node->get_type() == BDDNodeType::Call &&
         dynamic_cast<const Call *>(node)->get_call().function_name == SendToController::force_send_to_controller_bdd_node_function_name();
}

namespace {
u32 get_entries(const DS *ds) {
  switch (ds->type) {
  case DSType::VectorRegister:
    return dynamic_cast<const VectorRegister *>(ds)->capacity;
  case DSType::Register:
    return dynamic_cast<const Register *>(ds)->capacity;
  default:
    return 0;
  }
}
} // namespace

std::optional<controller_state_updates_t> SendToControllerFactory::get_controller_state_updates(const Context &ctx, const BDDNode *rest,
                                                                                                hit_rate_t hr) {
  const DataStructures &switch_ds          = ctx.get_target_ctx<TofinoContext>()->get_data_structures();
  const LibBDD::bdd_profile_t *bdd_profile = ctx.get_profiler().get_bdd_profile();
  const PerfOracle &perf_oracle            = ctx.get_perf_oracle();

  std::unordered_set<addr_t> written;
  rest->visit_nodes([&written](const BDDNode *future_node) {
    if (future_node->get_type() == BDDNodeType::Call && !is_forced_hand_off(future_node)) {
      const Call *call_node = dynamic_cast<const Call *>(future_node);
      if (LibBDD::get_function(call_node->get_call().function_name).state_effect == LibBDD::StateEffect::Stores) {
        if (const std::optional<addr_t> obj = get_obj_from_call(call_node)) {
          written.insert(*obj);
        }
      }
    }
    return BDDNodeVisitAction::Continue;
  });
  if (written.empty()) {
    return std::nullopt;
  }

  controller_state_updates_t updates{
      .keys_per_sec_in_profile   = hr.value * ctx.get_profiler().get_avg_pps(),
      .tables_written_per_key    = 0,
      .tables_expired_per_key    = 0,
      .objs_written_per_key      = std::vector<addr_t>(written.begin(), written.end()),
      .key_idle_timeout_sec      = 0,
      .key_pps_in_profile        = 0,
      .max_key_pps_to_controller = std::nullopt,
      .waiting_packets_lost      = true,
  };
  // A waiting key's packets come back here as long as they take the lookup that led here: their rate
  // is that lookup's, per key.
  for (const BDDNode *prev = rest->get_prev(); prev && bdd_profile->meta.elapsed > 0; prev = prev->get_prev()) {
    if (prev->get_type() != BDDNodeType::Call) {
      continue;
    }
    const std::optional<addr_t> obj = get_obj_from_call(dynamic_cast<const Call *>(prev));
    if (!obj || !written.contains(*obj) || !perf_oracle.has_switch_lookup(*obj)) {
      continue;
    }
    const auto map_stats = bdd_profile->stats_per_map.find(*obj);
    if (map_stats != bdd_profile->stats_per_map.end()) {
      for (const LibBDD::bdd_profile_t::map_stats_t::node_t &node : map_stats->second.nodes) {
        if (node.node == prev->get_id() && node.flows > 0) {
          updates.key_pps_in_profile = static_cast<double>(node.pkts) / node.flows / (bdd_profile->meta.elapsed / 1e9);
        }
      }
    } else if (switch_ds.has(*obj)) {
      // Without per-key statistics, the lookup's traffic spread over the entries it indexes.
      for (const DS *ds : switch_ds.get_ds(*obj)) {
        const u32 entries = get_entries(ds);
        if (entries > 0) {
          updates.key_pps_in_profile = ctx.get_profiler().get_hr(prev).value * ctx.get_profiler().get_avg_pps() / entries;
        }
      }
    }
    if (updates.key_pps_in_profile > 0) {
      break;
    }
  }
  if (ctx.get_expiration_data()) {
    updates.key_idle_timeout_sec = ctx.get_expiration_data()->expiration_time / 1e9;
  }
  return updates;
}

bool SendToControllerFactory::is_waiting_traffic_forwarded(const EP *ep, const BDDNode *punt, const BDDNode *rest) {
  Symbols dataplane_symbols = get_relevant_dataplane_state(ep, punt);
  dataplane_symbols.add(ep->get_bdd()->get_device());
  return !get_forwarding_without_controller(ep, rest, dataplane_symbols).isNull();
}

klee::ref<klee::Expr> SendToControllerFactory::get_forwarding_without_controller(const EP *ep, const BDDNode *rest,
                                                                                 const Symbols &dataplane_symbols) {
  klee::ref<klee::Expr> dst_device = rest->get_common_forwarding_device();
  if (dst_device.isNull()) {
    return nullptr;
  }

  for (const symbol_t &symbol : ep->get_bdd()->get_symbol_manager()->get_symbols_from_expr(dst_device).get()) {
    if (symbol.name != "packet_chunks" && !dataplane_symbols.has(symbol.name)) {
      return nullptr;
    }
  }

  bool headers_unchanged = true;
  rest->visit_nodes([&headers_unchanged](const BDDNode *future_node) {
    if (future_node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }
    const Call *call_node = dynamic_cast<const Call *>(future_node);
    if (call_node->get_call().function_name == "packet_return_chunk" && !ModifyHeaderFactory::returns_chunk_unchanged(future_node)) {
      headers_unchanged = false;
      return BDDNodeVisitAction::Stop;
    }
    return BDDNodeVisitAction::Continue;
  });

  return headers_unchanged ? dst_device : nullptr;
}

std::optional<spec_impl_t> SendToControllerFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  Context new_ctx = speculations.ctx;

  // Don't send to the controller if the node is already a route.
  if (node->get_type() == BDDNodeType::Route) {
    return {};
  }

  const hit_rate_t node_hr   = new_ctx.get_profiler().get_hr(node);
  port_ingress_t node_egress = ep->get_speculative_node_egress(node_hr, node, speculations);

  // The egress cannot hand a packet to the controller: it goes around once more first.
  if (is_past_egress_crossing(ep, node, speculations)) {
    new_ctx.get_mutable_perf_oracle().add_recirculated_traffic(node_egress);
  }

  new_ctx.get_mutable_perf_oracle().add_controller_traffic(node_egress);
  if (is_forced_hand_off(node) && is_waiting_traffic_forwarded(ep, node, node->get_next())) {
    new_ctx.get_mutable_perf_oracle().add_controller_traffic_forwarded_past_gate(node_hr);
  }
  if (!is_forced_hand_off(node)) {
    if (const std::optional<controller_state_updates_t> updates = get_controller_state_updates(new_ctx, node, node_hr)) {
      new_ctx.get_mutable_perf_oracle().add_controller_state_updates(*updates);
    }
  } else {
    if (std::optional<controller_state_updates_t> updates = new_ctx.get_perf_oracle().get_state_updates_at_hand_off(node->get_id())) {
      updates->waiting_packets_lost = !is_waiting_traffic_forwarded(ep, node, node->get_next());
      new_ctx.get_mutable_perf_oracle().add_controller_state_updates(*updates);
    }
  }

  spec_impl_t spec_impl(decide(ep, node), new_ctx);
  spec_impl.next_target = TargetType::Controller;

  return spec_impl;
}

struct initial_controller_logic_t {
  EPNode *head;
  EPNode *tail;
  Symbols extra_symbols;
  Symbols controller_generated_symbols;

  void update(EPNode *ep_node) {
    assert(ep_node);
    if (head == nullptr) {
      head = ep_node;
      tail = ep_node;
    } else {
      assert(tail);
      tail->set_children(ep_node);
      ep_node->set_prev(tail);
      tail = ep_node;
    }
  }

  void set_tail(EPNode *ep_node) {
    assert(ep_node);
    tail = ep_node;
  }
};

// Builds the prologue of the controller's program: what it has to do before it can pick up the
// BDD where the data plane left off.
//
// The controller resumes half way through the BDD, so it needs the symbols the data plane already
// produced -- the branch conditions it took, the values it read. Those come from two kinds of
// facts, and the difference is the whole point of this function:
//
//   - Facts about the PACKET (parsed headers, conditions on header fields) do not change. They are
//     replayed here, or carried up in the CPU header, and either way stay true.
//
//   - Facts about mutable STATE do not survive the trip. The packet reaches the controller
//     microseconds to milliseconds after the data plane looked, and the data plane keeps running at
//     line rate in between -- including other packets punted for the very same key. So for every
//     stateful lookup the data plane performed, we emit a controller-side lookup of the LIVE data
//     structure, which rebinds the hit/value symbol to what is true NOW.
//
// Concretely, without this: two packets for one key both miss a table and are both sent up. "miss"
// was correct for both when it was measured. By the time the controller handles the second, it has
// already installed the entry for the first -- and if it still believes "miss", it inserts a key
// that is already there.
//
// Which is why the switch below is exhaustive with no default: EVERY module that reads mutable
// state needs a case that re-reads it. Landing in the fall-through group at the bottom is a claim
// that the module observed nothing the controller could be wrong about -- true for Forward, Drop
// and ModifyHeader, and false, silently, for anything that looked at state.
initial_controller_logic_t build_initial_controller_logic(const EP *ep, const BDD *bdd, const EPLeaf active_leaf) {
  initial_controller_logic_t initial_controller_logic{
      .head                         = nullptr,
      .tail                         = nullptr,
      .extra_symbols                = {},
      .controller_generated_symbols = {},
  };

  struct prev_module_t {
    const Module *module;
    size_t chosen_child;
  };

  bool branch_conditions_found = false;

  std::vector<prev_module_t> prev_modules;

  Symbols relevant_symbols;
  // Seed with packet_chunks so prior packet_borrow_next_chunk calls count as relevant. NFs that
  // never touch the packet (e.g. fwd) have no packet_chunks symbol, so only add it if it exists.
  if (bdd->get_symbol_manager()->has_symbol("packet_chunks")) {
    relevant_symbols.add(bdd->get_symbol_manager()->get_symbol("packet_chunks"));
  }

  const EPNode *prev_node = active_leaf.node;
  const EPNode *curr_node = nullptr;
  while (prev_node) {
    const Module *module = prev_node->get_module();
    assert(module && "EPNode without module");

    prev_module_t prev_module{.module = module, .chosen_child = 0};

    const std::vector<EPNode *> &children = prev_node->get_children();
    for (size_t i = 0; i < children.size(); i++) {
      if (children[i] == curr_node) {
        prev_module.chosen_child = i;
        break;
      }
    }

    if (module->get_type() == ModuleType::Tofino_If) {
      const If *if_module                   = dynamic_cast<const If *>(module);
      const klee::ref<klee::Expr> condition = if_module->get_original_condition();
      const Symbols condition_symbols       = bdd->get_symbol_manager()->get_symbols_from_expr(condition);

      const bool var_free_condition = condition_symbols.empty();
      const bool dev_condition      = (condition_symbols.size() == 1 && condition_symbols.has("DEVICE"));

      if (!var_free_condition && !dev_condition) {
        prev_modules.insert(prev_modules.begin(), prev_module);
        branch_conditions_found = true;
        relevant_symbols.add(condition_symbols);
      }
    } else if (module->get_type() == ModuleType::Tofino_ParserExtraction) {
      prev_modules.insert(prev_modules.begin(), prev_module);
      branch_conditions_found = true;
    } else if (module->get_type() == ModuleType::Tofino_DnsGetResponse) {
      prev_modules.insert(prev_modules.begin(), prev_module);
    } else if (module->get_target() == TargetType::Tofino) {
      const TofinoModule *tofino_module  = dynamic_cast<const TofinoModule *>(module);
      const std::unordered_set<DS_ID> ds = tofino_module->get_generated_ds();
      if (!ds.empty()) {
        prev_modules.insert(prev_modules.begin(), prev_module);
      }
    }

    curr_node = prev_node;
    prev_node = prev_node->get_prev();
  }

  for (const prev_module_t &prev : prev_modules) {
    if (prev.module->get_type() == ModuleType::Tofino_ParserExtraction) {
      const ParserExtraction *parser_extraction_module = dynamic_cast<const ParserExtraction *>(prev.module);

      klee::ref<klee::Expr> length = solver_toolbox.exprBuilder->Constant(parser_extraction_module->get_length(), 16);

      Controller::ParseHeader *ctrl_parse_header =
          new Controller::ParseHeader(active_leaf.next, parser_extraction_module->get_hdr_addr(), parser_extraction_module->get_hdr(), length);

      EPNode *parse_header_ep_node = new EPNode(ctrl_parse_header);
      initial_controller_logic.update(parse_header_ep_node);
    }
  }

  if (!branch_conditions_found) {
    return initial_controller_logic;
  }

  // The packet's own cached insert put the key in the cache, so a live re-read would find it although
  // the packet's lookup missed: that miss travels with the packet, as a register's value does.
  const std::unordered_set<addr_t> objs_with_successful_cached_insert =
      get_objs_with_successful_cached_insert_on_path(active_leaf.node, bdd->get_symbol_manager());

  for (const prev_module_t &prev : prev_modules) {
    if (prev.module->get_node() && prev.module->get_node()->get_type() == BDDNodeType::Call) {
      const Call *call_node           = dynamic_cast<const Call *>(prev.module->get_node());
      const Symbols generated_symbols = call_node->get_local_symbols();
      bool is_relevant_call           = false;
      const bool is_stale_cell        = is_cell_read_on_switch_and_written_by_controller(prev.module, active_leaf.next);
      for (const symbol_t &symbol : generated_symbols.get()) {
        if (relevant_symbols.has(symbol.name) || (is_stale_cell && active_leaf.next->is_symbol_used_in_subtree(symbol.name))) {
          is_relevant_call = true;
          break;
        }
      }

      if (!is_relevant_call) {
        continue;
      }
    }

    // Why the exhaustive switch case statement here?
    // Because later if we add new modules the compiler warns us to update this.
    // Otherwise we might forget to add a new module here, leading to a hard bug to catch.
    switch (prev.module->get_type()) {
      // ========================================
      // Conditions that triggered the packet
      // being sent to the controller
      // ========================================

    case ModuleType::Tofino_If: {
      const If *if_module = dynamic_cast<const If *>(prev.module);

      // With a register's tests in place of what they stand for: the switch has the tests, and
      // may never have had the cell.
      const klee::ref<klee::Expr> condition = ep->get_ctx().get_target_ctx<TofinoContext>()->substituted(if_module->get_original_condition());
      initial_controller_logic.extra_symbols.add(bdd->get_symbol_manager()->get_symbols_from_expr(condition));

      Controller::If *ctrl_if                              = new Controller::If(active_leaf.next, condition);
      Controller::Then *ctrl_then                          = new Controller::Then(active_leaf.next);
      Controller::Else *ctrl_else                          = new Controller::Else(active_leaf.next);
      Controller::AbortTransaction *ctrl_abort_transaction = new Controller::AbortTransaction(active_leaf.next);

      EPNode *if_ep_node                = new EPNode(ctrl_if);
      EPNode *then_ep_node              = new EPNode(ctrl_then);
      EPNode *else_ep_node              = new EPNode(ctrl_else);
      EPNode *abort_transaction_ep_node = new EPNode(ctrl_abort_transaction);

      // Don't pass a constraint to the EP if node, otherwise it will later break the profiler.
      // We don't really care about it also, this is just boilerplate for correctness.
      if_ep_node->set_children(nullptr, then_ep_node, else_ep_node);
      then_ep_node->set_prev(if_ep_node);
      else_ep_node->set_prev(if_ep_node);

      initial_controller_logic.update(if_ep_node);

      // If the condition holds no longer true, we abort the transaction.
      // Update the tail with the next ep node.
      assert(prev.chosen_child == 0 || prev.chosen_child == 1);
      if (prev.chosen_child == 0) {
        else_ep_node->set_children(abort_transaction_ep_node);
        abort_transaction_ep_node->set_prev(else_ep_node);
        initial_controller_logic.set_tail(then_ep_node);
      } else {
        then_ep_node->set_children(abort_transaction_ep_node);
        abort_transaction_ep_node->set_prev(then_ep_node);
        initial_controller_logic.set_tail(else_ep_node);
      }
    } break;

      // ========================================
      // Controller writable data structure logic
      // ========================================

    case ModuleType::Tofino_MapTableLookup: {
      const MapTableLookup *map_table_lookup = dynamic_cast<const MapTableLookup *>(prev.module);

      Controller::DataplaneMapTableLookup *ctrl_map_table_lookup =
          new Controller::DataplaneMapTableLookup(active_leaf.next, map_table_lookup->get_obj(), map_table_lookup->get_original_key(),
                                                  map_table_lookup->get_value(), map_table_lookup->get_hit());

      EPNode *map_table_lookup_ep_node = new EPNode(ctrl_map_table_lookup);
      initial_controller_logic.update(map_table_lookup_ep_node);

      if (map_table_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(map_table_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(map_table_lookup->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_MapSetTableLookup: {
      const MapSetTableLookup *map_set_table_lookup = dynamic_cast<const MapSetTableLookup *>(prev.module);

      Controller::DataplaneMapSetTableLookup *ctrl_map_set_table_lookup = new Controller::DataplaneMapSetTableLookup(
          active_leaf.next, map_set_table_lookup->get_obj(), map_set_table_lookup->get_original_key(), map_set_table_lookup->get_hit());

      EPNode *map_set_table_lookup_ep_node = new EPNode(ctrl_map_set_table_lookup);
      initial_controller_logic.update(map_set_table_lookup_ep_node);

      if (map_set_table_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(map_set_table_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(map_set_table_lookup->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_GuardedMapTableLookup: {
      const GuardedMapTableLookup *guarded_map_table_lookup = dynamic_cast<const GuardedMapTableLookup *>(prev.module);

      Controller::DataplaneGuardedMapTableLookup *ctrl_guarded_map_table_lookup = new Controller::DataplaneGuardedMapTableLookup(
          active_leaf.next, guarded_map_table_lookup->get_obj(), guarded_map_table_lookup->get_original_key(), guarded_map_table_lookup->get_value(),
          guarded_map_table_lookup->get_hit());

      EPNode *guarded_map_table_lookup_ep_node = new EPNode(ctrl_guarded_map_table_lookup);
      initial_controller_logic.update(guarded_map_table_lookup_ep_node);

      if (guarded_map_table_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(guarded_map_table_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(
            dynamic_cast<const Call *>(guarded_map_table_lookup->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_GuardedMapTableGuardCheck: {
      const GuardedMapTableGuardCheck *guarded_map_table_guard_check = dynamic_cast<const GuardedMapTableGuardCheck *>(prev.module);

      Controller::DataplaneGuardedMapTableGuardCheck *ctrl_guarded_map_table_guard_check = new Controller::DataplaneGuardedMapTableGuardCheck(
          active_leaf.next, guarded_map_table_guard_check->get_obj(), guarded_map_table_guard_check->get_guard_allow(),
          guarded_map_table_guard_check->get_guard_allow_condition());

      EPNode *guarded_map_table_guard_check_ep_node = new EPNode(ctrl_guarded_map_table_guard_check);
      initial_controller_logic.update(guarded_map_table_guard_check_ep_node);

      if (guarded_map_table_guard_check->get_node()) {
        initial_controller_logic.extra_symbols.add(guarded_map_table_guard_check->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(
            dynamic_cast<const Call *>(guarded_map_table_guard_check->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_VectorTableLookup: {
      const VectorTableLookup *vector_table_lookup = dynamic_cast<const VectorTableLookup *>(prev.module);

      Controller::DataplaneVectorTableLookup *ctrl_vector_table_lookup = new Controller::DataplaneVectorTableLookup(
          active_leaf.next, vector_table_lookup->get_obj(), vector_table_lookup->get_key(), vector_table_lookup->get_value());

      EPNode *vector_table_lookup_ep_node = new EPNode(ctrl_vector_table_lookup);
      initial_controller_logic.update(vector_table_lookup_ep_node);

      if (vector_table_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(vector_table_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(vector_table_lookup->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_VectorRegisterLookup: {
      if (!is_cell_read_on_switch_and_written_by_controller(prev.module, active_leaf.next)) {
        break;
      }

      const VectorRegisterLookup *vector_register_lookup = dynamic_cast<const VectorRegisterLookup *>(prev.module);

      Controller::DataplaneVectorRegisterLookup *ctrl_vector_register_lookup = new Controller::DataplaneVectorRegisterLookup(
          active_leaf.next, vector_register_lookup->get_obj(), vector_register_lookup->get_index(), vector_register_lookup->get_value());

      EPNode *vector_register_lookup_ep_node = new EPNode(ctrl_vector_register_lookup);
      initial_controller_logic.update(vector_register_lookup_ep_node);

      initial_controller_logic.extra_symbols.add(vector_register_lookup->get_node()->get_used_symbols());
    } break;
    case ModuleType::Tofino_DchainTableLookup: {
      const DchainTableLookup *dchain_table_lookup = dynamic_cast<const DchainTableLookup *>(prev.module);

      if (!dchain_table_lookup->get_hit().has_value()) {
        break;
      }

      Controller::DataplaneDchainTableIsIndexAllocated *ctrl_dchain_is_index_allocated = new Controller::DataplaneDchainTableIsIndexAllocated(
          active_leaf.next, dchain_table_lookup->get_obj(), dchain_table_lookup->get_key(), dchain_table_lookup->get_hit().value());

      EPNode *dchain_is_index_allocated_ep_node = new EPNode(ctrl_dchain_is_index_allocated);
      initial_controller_logic.update(dchain_is_index_allocated_ep_node);

      if (dchain_table_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(dchain_table_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(dchain_table_lookup->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_FCFSCachedTableRead: {
      const FCFSCachedTableRead *fcfs_ct_read = dynamic_cast<const FCFSCachedTableRead *>(prev.module);
      if (objs_with_successful_cached_insert.contains(fcfs_ct_read->get_obj())) {
        break;
      }

      Controller::DataplaneFCFSCachedTableRead *ctrl_fcfs_ct_read =
          new Controller::DataplaneFCFSCachedTableRead(active_leaf.next, fcfs_ct_read->get_obj(), fcfs_ct_read->get_original_key(),
                                                       fcfs_ct_read->get_value(), fcfs_ct_read->get_map_has_this_key());

      EPNode *fcfs_ct_read_ep_node = new EPNode(ctrl_fcfs_ct_read);
      initial_controller_logic.update(fcfs_ct_read_ep_node);

      if (fcfs_ct_read->get_node()) {
        initial_controller_logic.extra_symbols.add(fcfs_ct_read->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(fcfs_ct_read->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_FCFSCachedTableReadInsert: {
      const FCFSCachedTableReadInsert *fcfs_ct_read_insert = dynamic_cast<const FCFSCachedTableReadInsert *>(prev.module);
      if (objs_with_successful_cached_insert.contains(fcfs_ct_read_insert->get_obj())) {
        break;
      }

      Controller::DataplaneFCFSCachedTableRead *ctrl_fcfs_ct_read =
          new Controller::DataplaneFCFSCachedTableRead(active_leaf.next, fcfs_ct_read_insert->get_obj(), fcfs_ct_read_insert->get_original_key(),
                                                       fcfs_ct_read_insert->get_read_value(), fcfs_ct_read_insert->get_map_has_this_key());

      EPNode *fcfs_ct_read_insert_ep_node = new EPNode(ctrl_fcfs_ct_read);
      initial_controller_logic.update(fcfs_ct_read_insert_ep_node);

      if (fcfs_ct_read_insert->get_node()) {
        initial_controller_logic.extra_symbols.add(fcfs_ct_read_insert->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(fcfs_ct_read_insert->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_FCFSCachedTableIsIndexAllocated: {
      const FCFSCachedTableIsIndexAllocated *fcfs_ct_is_index_allocated = dynamic_cast<const FCFSCachedTableIsIndexAllocated *>(prev.module);

      Controller::DataplaneFCFSCachedTableIsIndexAllocated *ctrl_fcfs_ct_is_index_allocated =
          new Controller::DataplaneFCFSCachedTableIsIndexAllocated(active_leaf.next, fcfs_ct_is_index_allocated->get_obj(),
                                                                   fcfs_ct_is_index_allocated->get_index(),
                                                                   fcfs_ct_is_index_allocated->get_is_allocated());

      EPNode *fcfs_ct_is_index_allocated_ep_node = new EPNode(ctrl_fcfs_ct_is_index_allocated);
      initial_controller_logic.update(fcfs_ct_is_index_allocated_ep_node);

      if (fcfs_ct_is_index_allocated->get_node()) {
        initial_controller_logic.extra_symbols.add(fcfs_ct_is_index_allocated->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(
            dynamic_cast<const Call *>(fcfs_ct_is_index_allocated->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_FCFSCachedSetRead: {
      const FCFSCachedSetRead *fcfs_cs_read = dynamic_cast<const FCFSCachedSetRead *>(prev.module);
      if (objs_with_successful_cached_insert.contains(fcfs_cs_read->get_obj())) {
        break;
      }

      Controller::DataplaneFCFSCachedSetRead *ctrl_fcfs_cs_read = new Controller::DataplaneFCFSCachedSetRead(
          active_leaf.next, fcfs_cs_read->get_obj(), fcfs_cs_read->get_original_key(), fcfs_cs_read->get_map_has_this_key());

      EPNode *fcfs_cs_read_ep_node = new EPNode(ctrl_fcfs_cs_read);
      initial_controller_logic.update(fcfs_cs_read_ep_node);

      if (fcfs_cs_read->get_node()) {
        initial_controller_logic.extra_symbols.add(fcfs_cs_read->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(fcfs_cs_read->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_FCFSCachedSetReadInsert: {
      const FCFSCachedSetReadInsert *fcfs_cs_read_insert = dynamic_cast<const FCFSCachedSetReadInsert *>(prev.module);
      if (objs_with_successful_cached_insert.contains(fcfs_cs_read_insert->get_obj())) {
        break;
      }

      Controller::DataplaneFCFSCachedSetRead *ctrl_fcfs_cs_read = new Controller::DataplaneFCFSCachedSetRead(
          active_leaf.next, fcfs_cs_read_insert->get_obj(), fcfs_cs_read_insert->get_original_key(), fcfs_cs_read_insert->get_map_has_this_key());

      EPNode *fcfs_cs_read_insert_ep_node = new EPNode(ctrl_fcfs_cs_read);
      initial_controller_logic.update(fcfs_cs_read_insert_ep_node);

      if (fcfs_cs_read_insert->get_node()) {
        initial_controller_logic.extra_symbols.add(fcfs_cs_read_insert->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(fcfs_cs_read_insert->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_HHTableRead: {
      const HHTableRead *hh_table_read = dynamic_cast<const HHTableRead *>(prev.module);

      Controller::DataplaneHHTableRead *ctrl_hh_table_read = new Controller::DataplaneHHTableRead(
          active_leaf.next, hh_table_read->get_obj(), hh_table_read->get_original_key(), hh_table_read->get_value(), hh_table_read->get_hit());

      EPNode *hh_table_read_ep_node = new EPNode(ctrl_hh_table_read);
      initial_controller_logic.update(hh_table_read_ep_node);

      if (hh_table_read->get_node()) {
        initial_controller_logic.extra_symbols.add(hh_table_read->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(hh_table_read->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_MeterUpdate: {
      const MeterUpdate *meter_update = dynamic_cast<const MeterUpdate *>(prev.module);

      const symbol_t is_tracing = dynamic_cast<const Call *>(meter_update->get_node())->get_local_symbol("is_tracing");

      Controller::DataplaneMeterIsTracing *ctrl_meter_is_tracing =
          new Controller::DataplaneMeterIsTracing(active_leaf.next, meter_update->get_obj(), meter_update->get_keys(), is_tracing);

      EPNode *meter_is_tracing_ep_node = new EPNode(ctrl_meter_is_tracing);
      initial_controller_logic.update(meter_is_tracing_ep_node);

      if (meter_update->get_node()) {
        initial_controller_logic.extra_symbols.add(meter_update->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(meter_update->get_node())->get_local_symbols());
      }
    } break;

    case ModuleType::Tofino_DnsGetResponse: {
      // The name is read from the packet again; the address, and whether there was one, come
      // with the packet: the records the parser stepped over are gone from it.
      const DnsGetResponse *dns_get_response = dynamic_cast<const DnsGetResponse *>(prev.module);

      Controller::DnsGetResponse *ctrl_dns_get_response =
          new Controller::DnsGetResponse(active_leaf.next, dns_get_response->get_msg_addr(), dns_get_response->get_length(),
                                         dns_get_response->get_dns_name(), dns_get_response->get_address(), dns_get_response->get_found());

      EPNode *dns_get_response_ep_node = new EPNode(ctrl_dns_get_response);
      initial_controller_logic.update(dns_get_response_ep_node);

      if (dns_get_response->get_node()) {
        initial_controller_logic.extra_symbols.add(dns_get_response->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(
            dynamic_cast<const Call *>(dns_get_response->get_node())->get_local_symbols().filter_by_base("dns_name"));
      }
    } break;
    case ModuleType::Tofino_CacheTableLookup: {
      const CacheTableLookup *cache_lookup = dynamic_cast<const CacheTableLookup *>(prev.module);

      Controller::DataplaneCacheTableLookup *ctrl_cache_lookup = new Controller::DataplaneCacheTableLookup(
          active_leaf.next, cache_lookup->get_obj(), cache_lookup->get_original_key(), cache_lookup->get_value(), cache_lookup->get_hit());

      EPNode *cache_lookup_ep_node = new EPNode(ctrl_cache_lookup);
      initial_controller_logic.update(cache_lookup_ep_node);

      if (cache_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(cache_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(cache_lookup->get_node())->get_local_symbols());
      }
    } break;
    case ModuleType::Tofino_LPMLookup: {
      const LPMLookup *lpm_lookup = dynamic_cast<const LPMLookup *>(prev.module);

      Controller::DataplaneLPMLookup *ctrl_lpm_lookup = new Controller::DataplaneLPMLookup(
          active_leaf.next, lpm_lookup->get_obj(), lpm_lookup->get_original_key(), lpm_lookup->get_value(), lpm_lookup->get_match());

      EPNode *lpm_lookup_ep_node = new EPNode(ctrl_lpm_lookup);
      initial_controller_logic.update(lpm_lookup_ep_node);

      if (lpm_lookup->get_node()) {
        initial_controller_logic.extra_symbols.add(lpm_lookup->get_node()->get_used_symbols());
        initial_controller_logic.controller_generated_symbols.add(dynamic_cast<const Call *>(lpm_lookup->get_node())->get_local_symbols());
      }
    } break;

      // ========================================
      // We don't care about hese
      // ========================================

    case ModuleType::InvalidModule:
    case ModuleType::Tofino_Ignore:
    case ModuleType::Tofino_SendToController:
    case ModuleType::Tofino_Forward:
    case ModuleType::Tofino_Drop:
    case ModuleType::Tofino_Broadcast:
    case ModuleType::Tofino_Recirculate:
    case ModuleType::Tofino_SendToEgress:
    case ModuleType::Tofino_Then:
    case ModuleType::Tofino_Else:
    case ModuleType::Tofino_ParserCondition:
    case ModuleType::Tofino_ParserExtraction:
    case ModuleType::Tofino_ParserReject:
    case ModuleType::Tofino_ModifyHeader:
    case ModuleType::Tofino_ChecksumUpdate:
    case ModuleType::Tofino_VectorRegisterUpdate:
    case ModuleType::Tofino_VectorRegisterModify:
    case ModuleType::Tofino_VectorRegisterSplitReadWrite:
    case ModuleType::Tofino_VectorRegisterReadConditionalUpdateSingleAction:
    case ModuleType::Tofino_VectorRegisterReadConditionalIncrement:
    case ModuleType::Tofino_VectorRegisterConditionalUpdate:
    case ModuleType::Tofino_VectorRegisterTestAndUpdate:
    case ModuleType::Tofino_FCFSCachedTableInsert:
    case ModuleType::Tofino_FCFSCachedSetInsert:
    case ModuleType::Tofino_HHTableOutOfBandUpdate:
    case ModuleType::Tofino_DecisionTreePredict: // Its result travels with the packet, as a register's does.
    case ModuleType::Tofino_CacheTablePut:
    case ModuleType::Tofino_CMSQuery:
    case ModuleType::Tofino_CMSIncrement:
    case ModuleType::Tofino_CMSIncAndQuery:
    case ModuleType::Tofino_BloomFilterQuery:
    case ModuleType::Tofino_BloomFilterSet:
    case ModuleType::Tofino_BloomFilterQueryAndSet:
    case ModuleType::Tofino_CuckooHashTableReadWrite:
    case ModuleType::Tofino_HashObj:
    case ModuleType::Tofino_Crc32HasherHash:
    case ModuleType::Tofino_VectorIncOrSwap:
    case ModuleType::Tofino_CountTrailingZeros:
    case ModuleType::Tofino_ApproximateSquare:
    case ModuleType::Tofino_MinMax:
    case ModuleType::Tofino_FindFirstSetBit:
    case ModuleType::Tofino_PowerOfTwo:
    case ModuleType::Tofino_Ln:
    case ModuleType::Tofino_Divide:
    case ModuleType::Tofino_ArithmeticOp:
    case ModuleType::Tofino_RotateLeft:
    case ModuleType::Tofino_RotateLeftShifts:
    case ModuleType::Controller_Ignore:
    case ModuleType::Controller_ParseHeader:
    case ModuleType::Controller_ModifyHeader:
    case ModuleType::Controller_ChecksumUpdate:
    case ModuleType::Controller_If:
    case ModuleType::Controller_Then:
    case ModuleType::Controller_Else:
    case ModuleType::Controller_Forward:
    case ModuleType::Controller_Broadcast:
    case ModuleType::Controller_Drop:
    case ModuleType::Controller_AbortTransaction:
    case ModuleType::Controller_DataplaneMapTableAllocate:
    case ModuleType::Controller_DataplaneMapTableLookup:
    case ModuleType::Controller_DataplaneMapTableUpdate:
    case ModuleType::Controller_DataplaneMapTableDelete:
    case ModuleType::Controller_DataplaneMapSetTableAllocate:
    case ModuleType::Controller_DataplaneMapSetTableLookup:
    case ModuleType::Controller_DataplaneMapSetTableUpdate:
    case ModuleType::Controller_DataplaneMapSetTableInsert:
    case ModuleType::Controller_DataplaneMapSetTableDelete:
    case ModuleType::Controller_DataplaneGuardedMapTableAllocate:
    case ModuleType::Controller_DataplaneGuardedMapTableLookup:
    case ModuleType::Controller_DataplaneGuardedMapTableGuardCheck:
    case ModuleType::Controller_DataplaneGuardedMapTableUpdate:
    case ModuleType::Controller_DataplaneGuardedMapTableDelete:
    case ModuleType::Controller_DataplaneVectorTableAllocate:
    case ModuleType::Controller_DataplaneVectorTableLookup:
    case ModuleType::Controller_DataplaneVectorTableUpdate:
    case ModuleType::Controller_DataplaneDchainTableAllocate:
    case ModuleType::Controller_DataplaneDchainTableIsIndexAllocated:
    case ModuleType::Controller_DataplaneDchainTableAllocateNewIndex:
    case ModuleType::Controller_DataplaneDchainTableFreeIndex:
    case ModuleType::Controller_DataplaneDchainTableRefreshIndex:
    case ModuleType::Controller_DataplaneVectorRegisterAllocate:
    case ModuleType::Controller_DataplaneVectorRegisterLookup:
    case ModuleType::Controller_DataplaneVectorRegisterUpdate:
    case ModuleType::Controller_DataplaneVectorIncOrSwap:
    case ModuleType::Controller_VectorIncOrSwap:
    case ModuleType::Controller_VectorPeriodicClear:
    case ModuleType::Controller_Crc32HasherInit:
    case ModuleType::Controller_Crc32HasherHash:
    case ModuleType::Controller_DataplaneFCFSCachedTableAllocate:
    case ModuleType::Controller_DataplaneFCFSCachedTableRead:
    case ModuleType::Controller_DataplaneFCFSCachedTableWrite:
    case ModuleType::Controller_DataplaneFCFSCachedTableAllocateAndWrite:
    case ModuleType::Controller_DataplaneFCFSCachedTableIsIndexAllocated:
    case ModuleType::Controller_DataplaneFCFSCachedSetAllocate:
    case ModuleType::Controller_DataplaneFCFSCachedSetRead:
    case ModuleType::Controller_DataplaneFCFSCachedSetWrite:
    case ModuleType::Controller_DataplaneFCFSCachedSetAllocateAndWrite:
    case ModuleType::Controller_DataplaneHHTableAllocate:
    case ModuleType::Controller_DataplaneHHTableRead:
    case ModuleType::Controller_DataplaneHHTableUpdate:
    case ModuleType::Controller_DataplaneHHTableIsIndexAllocated:
    case ModuleType::Controller_DataplaneHHTableDelete:
    case ModuleType::Controller_DataplaneHHTableOutOfBandUpdate:
    case ModuleType::Controller_DataplaneMeterAllocate:
    case ModuleType::Controller_DataplaneMeterInsert:
    case ModuleType::Controller_DataplaneMeterIsTracing:
    case ModuleType::Controller_DataplaneLPMAllocate:
    case ModuleType::Controller_DataplaneLPMUpdate:
    case ModuleType::Controller_DataplaneLPMLookup:
    case ModuleType::Controller_LPMAllocate:
    case ModuleType::Controller_LPMUpdate:
    case ModuleType::Controller_LPMLookup:
    case ModuleType::Controller_DataplaneCacheTableAllocate:
    case ModuleType::Controller_DataplaneCacheTableLookup:
    case ModuleType::Controller_DataplaneCacheTablePut:
    case ModuleType::Controller_CacheAllocate:
    case ModuleType::Controller_CacheGet:
    case ModuleType::Controller_CachePut:
    case ModuleType::Controller_DataplaneDecisionTreeAllocate:
    case ModuleType::Controller_DataplaneDecisionTreeFromFile:
    case ModuleType::Controller_DataplaneDecisionTreePredict:
    case ModuleType::Controller_DecisionTreeAllocate:
    case ModuleType::Controller_DecisionTreeFromFile:
    case ModuleType::Controller_DecisionTreePredict:
    case ModuleType::Controller_DnsGetResponse:
    case ModuleType::Controller_DataplaneCMSAllocate:
    case ModuleType::Controller_DataplaneCMSQuery:
    case ModuleType::Controller_DataplaneBloomFilterAllocate:
    case ModuleType::Controller_DataplaneBloomFilterQuery:
    case ModuleType::Controller_DataplaneBloomFilterSet:
    case ModuleType::Controller_DataplaneCuckooHashTableAllocate:
    case ModuleType::Controller_DataplaneExpireItemsSingleMapIteratively:
    case ModuleType::Controller_DchainAllocate:
    case ModuleType::Controller_DchainAllocateNewIndex:
    case ModuleType::Controller_DchainRejuvenateIndex:
    case ModuleType::Controller_DchainIsIndexAllocated:
    case ModuleType::Controller_DchainFreeIndex:
    case ModuleType::Controller_VectorAllocate:
    case ModuleType::Controller_VectorRead:
    case ModuleType::Controller_VectorWrite:
    case ModuleType::Controller_MapAllocate:
    case ModuleType::Controller_MapGet:
    case ModuleType::Controller_MapPut:
    case ModuleType::Controller_MapErase:
    case ModuleType::Controller_ChtAllocate:
    case ModuleType::Controller_ChtFindBackend:
    case ModuleType::Controller_HashObj:
    case ModuleType::Controller_FindFirstSetBit:
    case ModuleType::Controller_CountTrailingZeros:
    case ModuleType::Controller_ApproximateSquare:
    case ModuleType::Controller_Max:
    case ModuleType::Controller_Min:
    case ModuleType::Controller_PowerOfTwo:
    case ModuleType::Controller_Divide:
    case ModuleType::Controller_Ln:
    case ModuleType::Controller_ArithmeticOp:
    case ModuleType::Controller_RotateLeft:
    case ModuleType::Controller_TokenBucketAllocate:
    case ModuleType::Controller_TokenBucketIsTracing:
    case ModuleType::Controller_TokenBucketTrace:
    case ModuleType::Controller_TokenBucketUpdateAndCheck:
    case ModuleType::Controller_TokenBucketExpire:
    case ModuleType::Controller_CMSAllocate:
    case ModuleType::Controller_CMSUpdate:
    case ModuleType::Controller_CMSQuery:
    case ModuleType::Controller_CMSIncrement:
    case ModuleType::Controller_CMSCountMin:
    case ModuleType::Controller_BloomFilterAllocate:
    case ModuleType::Controller_BloomFilterSet:
    case ModuleType::Controller_BloomFilterQuery:
    case ModuleType::x86_Ignore:
    case ModuleType::x86_If:
    case ModuleType::x86_Then:
    case ModuleType::x86_Else:
    case ModuleType::x86_Forward:
    case ModuleType::x86_Drop:
    case ModuleType::x86_Broadcast:
    case ModuleType::x86_ParseHeader:
    case ModuleType::x86_ModifyHeader:
    case ModuleType::x86_ChecksumUpdate:
    case ModuleType::x86_MapGet:
    case ModuleType::x86_MapPut:
    case ModuleType::x86_MapErase:
    case ModuleType::x86_VectorRead:
    case ModuleType::x86_VectorWrite:
    case ModuleType::x86_DchainAllocateNewIndex:
    case ModuleType::x86_DchainRejuvenateIndex:
    case ModuleType::x86_DchainIsIndexAllocated:
    case ModuleType::x86_DchainFreeIndex:
    case ModuleType::x86_CMSIncrement:
    case ModuleType::x86_CMSCountMin:
    case ModuleType::x86_CMSPeriodicCleanup:
    case ModuleType::x86_ExpireItemsSingleMap:
    case ModuleType::x86_ExpireItemsSingleMapIteratively:
    case ModuleType::x86_ChtFindBackend:
    case ModuleType::x86_HashObj:
    case ModuleType::x86_Crc32HasherHash:
    case ModuleType::x86_VectorIncOrSwap:
    case ModuleType::x86_VectorPeriodicClear:
    case ModuleType::x86_TokenBucketIsTracing:
    case ModuleType::x86_TokenBucketTrace:
    case ModuleType::x86_TokenBucketUpdateAndCheck:
    case ModuleType::x86_TokenBucketExpire:
      break;
    }
  }

  return initial_controller_logic;
}

std::vector<impl_t> SendToControllerFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const EPLeaf active_leaf = ep->get_active_leaf();

  // We can't send to the controller if a forwarding decision was already made.
  if (active_leaf.node && past_egress_crossing_stc(active_leaf.node)) {
    return decline("past an egress crossing");
  }

  if (active_leaf.node && active_leaf.node->forwarding_decision_already_made()) {
    return decline("a forwarding decision was already made on this pass");
  }

  // Don't send to the controller if the node is already a route.
  if (node->get_type() == BDDNodeType::Route) {
    return decline("a route node has nothing to hand off");
  }

  if (has_min_max_not_computed_yet(get_tna(ep), active_leaf.node)) {
    return decline("a min/max left to its register action is not computed until that action's return");
  }

  const bool force_send_to_controller_bdd_node = is_forced_hand_off(node);

  // Otherwise we can send to the controller wherever the forwarding table still has a stage after.
  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);
  if (!get_mutable_tofino_ctx(new_ep.get())->place_forwarding_table_after(TofinoContext::get_control_deps(ep, node))) {
    return decline("no stage for the forwarding table after the hand-off");
  }

  const initial_controller_logic_t initial_controller_logic = build_initial_controller_logic(ep, ep->get_bdd(), active_leaf);

  Symbols symbols = get_relevant_dataplane_state(ep, node);
  symbols.add(initial_controller_logic.extra_symbols);
  symbols.remove(initial_controller_logic.controller_generated_symbols);
  symbols.remove("packet_chunks");
  symbols.remove("next_time");
  symbols.remove("pkt_len");

  // A write-only vector_borrow is ignored on this side, so the value it stands for was never
  // read here: the controller's write borrows or reads the cell itself. Unless the register access
  // that returns the cell hands it back: a modification does (the cell as the borrow read it, or the
  // new cell when it absorbed a min/max), and a condition past it may read it.
  Symbols handed_back;
  for (const EPNode *prev = active_leaf.node; prev; prev = prev->get_prev()) {
    if (const VectorRegisterModify *modify = dynamic_cast<const VectorRegisterModify *>(prev->get_module())) {
      klee::ref<klee::Expr> value = modify->get_absorbed_result().isNull() ? modify->get_cell() : modify->get_absorbed_result();
      handed_back.add(ep->get_bdd()->get_symbol_manager()->get_symbols_from_expr(value));
    }
  }
  for (const EPNode *prev = active_leaf.node; prev; prev = prev->get_prev()) {
    const Module *prev_module = prev->get_module();
    if (prev_module->get_type() == ModuleType::Tofino_Ignore && prev_module->get_node() && prev_module->get_node()->get_type() == BDDNodeType::Call) {
      for (const symbol_t &symbol : dynamic_cast<const Call *>(prev_module->get_node())->get_local_symbols().get()) {
        if (!handed_back.has(symbol.name)) {
          symbols.remove(symbol.name);
        }
      }
    }
  }

  // Only a forced hand-off sits under a punt gate.
  klee::ref<klee::Expr> gated_dst_device;
  if (force_send_to_controller_bdd_node) {
    Symbols dataplane_symbols = symbols;
    dataplane_symbols.add(ep->get_bdd()->get_device());
    gated_dst_device = get_forwarding_without_controller(ep, node->get_next(), dataplane_symbols);
  }

  Module *module   = new SendToController(node, symbols, gated_dst_device);
  EPNode *s2c_node = new EPNode(module);

  EPNode *ep_node_leaf = s2c_node;

  if (initial_controller_logic.head) {
    s2c_node->set_children(initial_controller_logic.head);
    initial_controller_logic.head->set_prev(s2c_node);
    ep_node_leaf = initial_controller_logic.tail;
    assert(ep_node_leaf && "Leaf is not supposed to be null");
  }

  // Now we need to replicate the parsing operations that were done before.
  const BDDNode *next          = force_send_to_controller_bdd_node ? node->get_next() : node;
  std::unique_ptr<BDD> new_bdd = replicate_hdr_parsing_ops(ep, node, next);

  // Note that we don't point to the next BDD node, as it was not actually implemented.
  // We are delegating the implementation to other platform.
  const EP::BDDNodeMarking bdd_node_marking = force_send_to_controller_bdd_node ? EP::BDDNodeMarking::Processed : EP::BDDNodeMarking::Unprocessed;
  EPLeaf leaf(ep_node_leaf, next);
  new_ep->process_leaf(s2c_node, {leaf}, bdd_node_marking);

  if (new_bdd) {
    new_ep->replace_bdd(std::move(new_bdd));
  }

  const hit_rate_t hr = new_ep->get_ctx().get_profiler().get_hr(s2c_node);
  new_ep->get_mutable_ctx().get_mutable_perf_oracle().add_controller_traffic(new_ep->get_node_egress(hr, s2c_node));
  if (!gated_dst_device.isNull()) {
    new_ep->get_mutable_ctx().get_mutable_perf_oracle().add_controller_traffic_forwarded_past_gate(hr);
  }
  if (!force_send_to_controller_bdd_node) {
    if (const std::optional<controller_state_updates_t> updates = get_controller_state_updates(ep->get_ctx(), node, hr)) {
      new_ep->get_mutable_ctx().get_mutable_perf_oracle().add_controller_state_updates(*updates);
    }
  } else {
    if (std::optional<controller_state_updates_t> updates = ep->get_ctx().get_perf_oracle().get_state_updates_at_hand_off(node->get_id())) {
      updates->waiting_packets_lost = gated_dst_device.isNull();
      new_ep->get_mutable_ctx().get_mutable_perf_oracle().add_controller_state_updates(*updates);
    }
  }

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> SendToControllerFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  // We don't actually create a module for recirculation.
  return {};
}

} // namespace Tofino
} // namespace LibSynapse