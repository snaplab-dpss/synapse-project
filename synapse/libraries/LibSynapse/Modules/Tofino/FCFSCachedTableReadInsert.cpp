#include <LibSynapse/Modules/Tofino/FCFSCachedTableReadInsert.h>
#include <LibSynapse/Modules/Tofino/If.h>
#include <LibSynapse/Modules/Tofino/Then.h>
#include <LibSynapse/Modules/Tofino/Else.h>
#include <LibSynapse/Modules/Tofino/SendToController.h>
#include <LibSynapse/Modules/Controller/DataplaneFCFSCachedTableWrite.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibBDD/BDD.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::BDDNodeManager;
using LibBDD::Branch;
using LibBDD::branch_direction_t;
using LibBDD::Call;
using LibBDD::call_t;
using LibBDD::Route;

using LibSynapse::Controller::DataplaneFCFSCachedTableWrite;

using LibCore::expr_addr_to_obj_addr;

namespace {

struct fcfs_ct_data_t {
  addr_t obj;
  klee::ref<klee::Expr> original_key;
  std::vector<klee::ref<klee::Expr>> keys;
  klee::ref<klee::Expr> read_value;
  klee::ref<klee::Expr> write_value;
  symbol_t map_has_this_key;
  u32 capacity;
  map_coalescing_objs_t map_objs;
};

fcfs_ct_data_t get_fcfs_ct_data(const Context &ctx, const Call *map_get, const Call *map_put) {
  const call_t &get_call = map_get->get_call();
  const call_t &put_call = map_put->get_call();

  fcfs_ct_data_t data;
  data.obj              = expr_addr_to_obj_addr(get_call.args.at("map").expr);
  data.original_key     = get_call.args.at("key").in;
  data.keys             = TofinoModuleFactory::partition_expr_for_registers(ctx, data.original_key);
  data.read_value       = get_call.args.at("value_out").out;
  data.write_value      = put_call.args.at("value").expr;
  data.map_has_this_key = map_get->get_local_symbol("map_has_this_key");
  data.capacity         = ctx.get_map_config(data.obj).capacity;

  return data;
}

struct pattern_t {
  const Call *map_get;
  const Call *map_put;
  const Call *dchain_allocate_new_index;
  branch_direction_t index_alloc_success_direction;
  const BDDNode *on_read_success;
  const BDDNode *on_read_failure;
  const BDDNode *on_insert_success;
  const BDDNode *on_insert_failure;
  symbol_t map_has_this_key;
  symbol_t new_index;
  symbol_t index_allocation_success;
};

bool is_acceptable_vector_borrow(const Context &ctx, const BDD *bdd, const BDDNode *node, const Call *map_put) {
  if (node->get_type() != BDDNodeType::Call) {
    return false;
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  if (!vector_borrow->is_vector_write()) {
    return false;
  }

  const addr_t map_obj    = expr_addr_to_obj_addr(map_put->get_call().args.at("map").expr);
  const addr_t vector_obj = expr_addr_to_obj_addr(vector_borrow->get_call().args.at("vector").expr);

  const std::optional<map_coalescing_objs_t> map_coalescing_objs = ctx.get_map_coalescing_objs(vector_obj);
  if (!map_coalescing_objs.has_value()) {
    return false;
  }

  if (map_coalescing_objs->map != map_obj) {
    return false;
  }

  if (vector_borrow->get_next() != map_put) {
    return false;
  }

  return true;
}

bool is_read_insert_pattern(const Context &ctx, const BDD *bdd, const BDDNode *node, pattern_t &pattern) {
  if (node->get_type() != BDDNodeType::Call) {
    return false;
  }

  const Call *map_get = dynamic_cast<const Call *>(node);

  branch_direction_t map_get_success_direction;
  if (!bdd->is_map_get_and_branch_checking_success(map_get, map_get->get_next(), map_get_success_direction)) {
    return false;
  }

  const BDDNode *on_read_success = map_get_success_direction.get_success_node();
  const BDDNode *on_read_failure = map_get_success_direction.get_failure_node();

  if (on_read_failure->get_type() != BDDNodeType::Call) {
    return false;
  }

  const addr_t obj = expr_addr_to_obj_addr(map_get->get_call().args.at("map").expr);

  const std::optional<map_coalescing_objs_t> map_objs = ctx.get_map_coalescing_objs(obj);
  if (!map_objs.has_value()) {
    return false;
  }

  const Call *dchain_allocate_new_index = dynamic_cast<const Call *>(on_read_failure);
  if (!bdd->is_index_alloc_on_unsuccessful_map_get(dchain_allocate_new_index, map_objs.value())) {
    return false;
  }

  pattern.index_alloc_success_direction = bdd->find_branch_checking_index_alloc(dchain_allocate_new_index);
  if (pattern.index_alloc_success_direction.branch == nullptr) {
    return false;
  }

  const BDDNode *on_index_allocation_success = pattern.index_alloc_success_direction.get_success_node();
  const BDDNode *on_index_allocation_failure = pattern.index_alloc_success_direction.get_failure_node();

  if (on_index_allocation_success->get_type() != BDDNodeType::Call) {
    return false;
  }

  std::vector<const Call *> future_map_puts;
  if (!bdd->is_map_update_with_dchain(dchain_allocate_new_index, map_objs.value(), future_map_puts) || future_map_puts.size() != 1) {
    return false;
  }

  const Call *map_put = dynamic_cast<const Call *>(future_map_puts[0]);

  if (on_index_allocation_success != map_put && !is_acceptable_vector_borrow(ctx, bdd, on_index_allocation_success, map_put)) {
    return false;
  }

  pattern.map_get                   = map_get;
  pattern.map_put                   = map_put;
  pattern.dchain_allocate_new_index = dchain_allocate_new_index;
  pattern.on_read_success           = on_read_success;
  pattern.on_read_failure           = on_read_failure;
  pattern.on_insert_success         = map_put->get_next();
  pattern.on_insert_failure         = on_index_allocation_failure;
  pattern.map_has_this_key          = map_get->get_local_symbol("map_has_this_key");
  pattern.new_index                 = dchain_allocate_new_index->get_local_symbol("new_index");
  pattern.index_allocation_success  = dchain_allocate_new_index->get_local_symbol("not_out_of_space");

  return true;
}

std::vector<const BDDNode *> get_nodes_to_speculatively_ignore(const EP *ep, const BDDNode *node, map_coalescing_objs_t map_objs,
                                                               klee::ref<klee::Expr> key) {
  // Don't ignore the vectors.
  map_objs.vectors.clear();

  const std::vector<const Call *> coalescing_nodes = node->get_coalescing_nodes_from_key(key, map_objs);

  std::vector<const BDDNode *> nodes_to_ignore;
  for (const Call *coalescing_node : coalescing_nodes) {
    if (coalescing_node == node) {
      continue;
    }

    nodes_to_ignore.push_back(coalescing_node);
  }

  return nodes_to_ignore;
}

struct bddnode_translations_pair_t {
  BDDNode *new_node;
  std::vector<symbol_translation_t> translations;
};

bddnode_translations_pair_t add_dchain_allocate_new_index_clone_on_cached_insert_failed(BDD *bdd, const BDDNode *dchain_allocate_new_index,
                                                                                        Branch *cached_insert_branch) {
  bddnode_translations_pair_t bddnode_translations_pair;

  bdd_node_id_t &id       = bdd->get_mutable_id();
  BDDNodeManager &manager = bdd->get_mutable_manager();

  Call *dchain_allocate_new_index_on_cached_insert_failed = dynamic_cast<Call *>(dchain_allocate_new_index->clone(manager, true));
  dchain_allocate_new_index_on_cached_insert_failed->recursive_update_ids(id);

  bddnode_translations_pair.new_node     = dchain_allocate_new_index_on_cached_insert_failed;
  bddnode_translations_pair.translations = dchain_allocate_new_index_on_cached_insert_failed->sync_local_symbols_and_recursively_update_children();

  cached_insert_branch->set_on_false(dchain_allocate_new_index_on_cached_insert_failed);
  dchain_allocate_new_index_on_cached_insert_failed->set_prev(cached_insert_branch);

  return bddnode_translations_pair;
}

BDDNode *send_to_controller_on_cached_insert_failed(BDD *bdd, const Branch *cached_insert_branch) {
  const BDDNode *on_cached_insert_failed = cached_insert_branch->get_on_false();
  symbol_t symbol_reordering_barrier     = bdd->get_reordering_barrier_symbol();
  return bdd->add_new_symbol_generator_function(
      on_cached_insert_failed->get_id(), SendToController::force_send_to_controller_bdd_node_function_name(), Symbols({symbol_reordering_barrier}));
}

BDDNode *delete_coalescing_nodes_and_alloc_failure_on_success(BDD *bdd, BDDNode *on_success, const pattern_t &pattern, map_coalescing_objs_t map_objs,
                                                              klee::ref<klee::Expr> key,
                                                              std::vector<klee::ref<klee::Expr>> &deleted_branch_constraints) {
  // Don't remove the vectors, we only care about the map and dchain for FCFS CT.
  map_objs.vectors.clear();

  const std::vector<const Call *> targets = on_success->get_coalescing_nodes_from_key(key, map_objs);
  for (const BDDNode *target : targets) {
    BDDNode *new_node = bdd->delete_non_branch(target->get_id());
    if (target->get_id() == on_success->get_id()) {
      on_success = new_node;
    }
  }

  const branch_direction_t index_alloc_check = bdd->find_branch_checking_index_alloc(pattern.dchain_allocate_new_index, on_success);
  if (index_alloc_check.branch) {
    deleted_branch_constraints = index_alloc_check.branch->get_ordered_branch_constraints();

    klee::ref<klee::Expr> extra_constraint = index_alloc_check.branch->get_condition();

    // If we want to keep the direction on true, we must remove the on false.
    if (index_alloc_check.direction) {
      extra_constraint = solver_toolbox.exprBuilder->Not(extra_constraint);
    }

    deleted_branch_constraints.push_back(extra_constraint);

    const BDD::BranchDeletionAction branch_deletion_action =
        index_alloc_check.direction ? BDD::BranchDeletionAction::KeepOnTrue : BDD::BranchDeletionAction::KeepOnFalse;
    BDDNode *new_node = bdd->delete_branch(index_alloc_check.branch->get_id(), branch_deletion_action);
    if (index_alloc_check.branch->get_id() == on_success->get_id()) {
      on_success = new_node;
    }
  }

  return on_success;
}

struct rebuilt_bdd_result_t {
  std::unique_ptr<BDD> bdd;
  BDDNode *on_read_success;
  BDDNode *on_cached_insert_success;
  BDDNode *on_cached_insert_failed;
};

rebuilt_bdd_result_t rebuild_bdd(EP *new_ep, const pattern_t &pattern, const fcfs_ct_data_t &fcfs_ct_data,
                                 const map_coalescing_objs_t &map_coalescing_objs, klee::ref<klee::Expr> read_success_condition,
                                 const symbol_t &cached_insert_success, klee::ref<klee::Expr> cached_insert_success_condition, u32 cache_capacity) {
  rebuilt_bdd_result_t result;

  const BDD *old_bdd = new_ep->get_bdd();
  result.bdd         = std::make_unique<BDD>(*old_bdd);

  result.on_read_success = result.bdd->get_mutable_node_by_id(pattern.on_read_success->get_id());

  dynamic_cast<Call *>(result.bdd->get_mutable_node_by_id(pattern.dchain_allocate_new_index->get_id()))->add_local_symbol(cached_insert_success);

  Branch *cached_insert_branch =
      result.bdd->add_cloned_branch(pattern.dchain_allocate_new_index->get_next()->get_id(), cached_insert_success_condition);
  result.on_cached_insert_success = cached_insert_branch->get_mutable_on_true();

  const bddnode_translations_pair_t bddnode_translations_pair =
      add_dchain_allocate_new_index_clone_on_cached_insert_failed(result.bdd.get(), pattern.dchain_allocate_new_index, cached_insert_branch);

  result.on_cached_insert_failed = bddnode_translations_pair.new_node;
  result.on_cached_insert_failed = send_to_controller_on_cached_insert_failed(result.bdd.get(), cached_insert_branch);

  std::vector<klee::ref<klee::Expr>> deleted_branch_constraints;
  result.on_cached_insert_success = delete_coalescing_nodes_and_alloc_failure_on_success(
      result.bdd.get(), result.on_cached_insert_success, pattern, map_coalescing_objs, fcfs_ct_data.original_key, deleted_branch_constraints);

  const hit_rate_t cache_hit_rate = TofinoModuleFactory::get_fcfs_ct_cache_hit_rate(new_ep->get_ctx(), new_ep->get_bdd(), pattern.map_get,
                                                                                    fcfs_ct_data.original_key, cache_capacity);

  new_ep->get_mutable_ctx().get_mutable_profiler().insert_relative(pattern.dchain_allocate_new_index->get_ordered_branch_constraints(),
                                                                   cached_insert_success_condition, cache_hit_rate);
  new_ep->get_mutable_ctx().get_mutable_profiler().translate(result.bdd->get_mutable_symbol_manager(), bddnode_translations_pair.new_node,
                                                             bddnode_translations_pair.translations);

  if (!deleted_branch_constraints.empty()) {
    new_ep->get_mutable_ctx().get_mutable_profiler().remove(deleted_branch_constraints);
  }

  return result;
}

klee::ref<klee::Expr> build_read_success_condition(klee::ref<klee::Expr> map_has_this_key) {
  klee::ref<klee::Expr> zero = solver_toolbox.exprBuilder->Constant(0, map_has_this_key->getWidth());
  return solver_toolbox.exprBuilder->Ne(map_has_this_key, zero);
}

klee::ref<klee::Expr> build_cached_insert_success_condition(const symbol_t &cached_insert_success) {
  klee::ref<klee::Expr> zero = solver_toolbox.exprBuilder->Constant(0, cached_insert_success.expr->getWidth());
  return solver_toolbox.exprBuilder->Ne(cached_insert_success.expr, zero);
}

std::unique_ptr<EP> concretize(const EP *ep, const BDDNode *node, const pattern_t &pattern, const fcfs_ct_data_t &fcfs_ct_data,
                               const map_coalescing_objs_t &map_coalescing_objs, const symbol_t &cached_insert_success, u32 cache_capacity) {
  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  FCFSCachedTable *fcfs_ct = TofinoModuleFactory::build_or_reuse_fcfs_ct(new_ep.get(), pattern.map_get, map_coalescing_objs.map,
                                                                         fcfs_ct_data.original_key, fcfs_ct_data.capacity, cache_capacity);
  if (!fcfs_ct) {
    return nullptr;
  }

  klee::ref<klee::Expr> map_has_this_key_condition      = build_read_success_condition(pattern.map_has_this_key.expr);
  klee::ref<klee::Expr> cached_insert_success_condition = build_cached_insert_success_condition(cached_insert_success);
  rebuilt_bdd_result_t rebuilt_bdd_result = rebuild_bdd(new_ep.get(), pattern, fcfs_ct_data, map_coalescing_objs, map_has_this_key_condition,
                                                        cached_insert_success, cached_insert_success_condition, cache_capacity);

  const Symbols symbols = TofinoModuleFactory::get_relevant_dataplane_state(ep, pattern.on_insert_success);

  Module *module =
      new FCFSCachedTableReadInsert(pattern.map_get, fcfs_ct->id, fcfs_ct_data.obj, fcfs_ct_data.original_key, fcfs_ct_data.keys,
                                    fcfs_ct_data.read_value, fcfs_ct_data.write_value, fcfs_ct_data.map_has_this_key, cached_insert_success);

  Module *if_read_module                    = new If(pattern.map_get, map_has_this_key_condition, {map_has_this_key_condition});
  Module *read_then_module                  = new Then(pattern.map_get);
  Module *read_else_module                  = new Else(pattern.map_get);
  Module *if_cached_insert_success_module   = new If(pattern.map_get, cached_insert_success_condition, {cached_insert_success_condition});
  Module *cached_insert_success_then_module = new Then(pattern.map_get);
  Module *cached_insert_success_else_module = new Else(pattern.map_get);

  EPNode *fcfs_ct_read_insert_node        = new EPNode(module);
  EPNode *if_read_node                    = new EPNode(if_read_module);
  EPNode *read_then_node                  = new EPNode(read_then_module);
  EPNode *read_else_node                  = new EPNode(read_else_module);
  EPNode *if_cached_insert_success_node   = new EPNode(if_cached_insert_success_module);
  EPNode *cached_insert_success_then_node = new EPNode(cached_insert_success_then_module);
  EPNode *cached_insert_success_else_node = new EPNode(cached_insert_success_else_module);

  fcfs_ct_read_insert_node->set_children(if_read_node);
  if_read_node->set_prev(fcfs_ct_read_insert_node);

  if_read_node->set_children(map_has_this_key_condition, read_then_node, read_else_node);
  read_then_node->set_prev(if_read_node);
  read_else_node->set_prev(if_read_node);

  read_else_node->set_children(if_cached_insert_success_node);
  if_cached_insert_success_node->set_prev(read_else_node);

  if_cached_insert_success_node->set_children(cached_insert_success_condition, cached_insert_success_then_node, cached_insert_success_else_node);
  cached_insert_success_then_node->set_prev(if_cached_insert_success_node);
  cached_insert_success_else_node->set_prev(if_cached_insert_success_node);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), map_coalescing_objs.map, DSImpl::Tofino_FCFSCachedTable);
  ctx.save_ds_impl(node->get_id(), map_coalescing_objs.dchain, DSImpl::Tofino_FCFSCachedTable);

  TofinoContext *tofino_ctx = TofinoModuleFactory::get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), pattern.map_get, map_coalescing_objs.map, fcfs_ct);

  EPLeaf on_read_leaf(read_then_node, rebuilt_bdd_result.on_read_success);
  EPLeaf on_cached_insert_success_leaf(cached_insert_success_then_node, rebuilt_bdd_result.on_cached_insert_success);
  EPLeaf on_cached_insert_failed_leaf(cached_insert_success_else_node, rebuilt_bdd_result.on_cached_insert_failed);

  new_ep->process_leaf(fcfs_ct_read_insert_node, {on_read_leaf, on_cached_insert_success_leaf, on_cached_insert_failed_leaf});
  const bdd_node_id_t hand_off_id = rebuilt_bdd_result.on_cached_insert_failed->get_id();
  new_ep->replace_bdd(std::move(rebuilt_bdd_result.bdd));
  if (const std::optional<controller_state_updates_t> state_updates = TofinoModuleFactory::get_fcfs_cache_controller_state_updates(
          new_ep.get(), new_ep->get_ctx(), new_ep->get_bdd()->get_node_by_id(hand_off_id), map_coalescing_objs.map, fcfs_ct->cache_capacity)) {
    new_ep->get_mutable_ctx().get_mutable_perf_oracle().set_state_updates_at_hand_off(hand_off_id, *state_updates);
  }

  return new_ep;
}
} // namespace

std::optional<spec_impl_t> FCFSCachedTableReadInsertFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  pattern_t pattern;
  if (!is_read_insert_pattern(ep->get_ctx(), ep->get_bdd(), node, pattern)) {
    return {};
  }

  const fcfs_ct_data_t data = get_fcfs_ct_data(ep->get_ctx(), pattern.map_get, pattern.map_put);

  const std::optional<map_coalescing_objs_t> map_coalescing_objs = ep->get_ctx().get_map_coalescing_objs(data.obj);
  if (!map_coalescing_objs.has_value()) {
    return {};
  }

  if (!speculations.ctx.can_impl_ds(map_coalescing_objs->map, DSImpl::Tofino_FCFSCachedTable) ||
      !speculations.ctx.can_impl_ds(map_coalescing_objs->dchain, DSImpl::Tofino_FCFSCachedTable)) {
    return {};
  }

  bool requires_recirculation = false;
  if (was_ds_already_used(ep->get_leaf_ep_node_from_bdd_node(node), speculations, node, map_coalescing_objs->map, DSImpl::Tofino_FCFSCachedTable,
                          build_fcfs_ct_id(map_coalescing_objs->map))) {
    requires_recirculation = true;
  }

  hit_rate_t chosen_success_estimation = 0_hr;
  u32 chosen_cache_capacity            = 0;
  bool successfully_placed             = false;

  std::vector<u32> allowed_cache_capacities = enum_fcfs_ct_cache_capacities(data.capacity);
  std::sort(allowed_cache_capacities.begin(), allowed_cache_capacities.end(), std::greater<int>());

  for (u32 cache_capacity : allowed_cache_capacities) {
    const hit_rate_t cache_hit_rate =
        TofinoModuleFactory::get_fcfs_ct_cache_hit_rate(ep->get_ctx(), ep->get_bdd(), pattern.map_get, data.original_key, cache_capacity);

    if (!can_build_or_reuse_fcfs_ct(ep, node, map_coalescing_objs->map, data.original_key, data.capacity, cache_capacity)) {
      continue;
    }

    if (!successfully_placed || cache_hit_rate > chosen_success_estimation) {
      chosen_success_estimation = cache_hit_rate;
      chosen_cache_capacity     = cache_capacity;
    }

    successfully_placed = true;
  }

  if (!successfully_placed) {
    return {};
  }

  Context new_ctx = speculations.ctx;

  new_ctx.save_ds_impl(node->get_id(), map_coalescing_objs->map, DSImpl::Tofino_FCFSCachedTable);
  new_ctx.save_ds_impl(node->get_id(), map_coalescing_objs->dchain, DSImpl::Tofino_FCFSCachedTable);

  if (requires_recirculation) {
    new_ctx.get_mutable_perf_oracle().add_recirculated_traffic(
        ep->get_speculative_node_egress(new_ctx.get_profiler().get_hr(node), node, speculations));
  }

  speculate_sending_to_controller(ep, pattern.dchain_allocate_new_index, new_ctx, speculations, 1_hr - chosen_success_estimation,
                                  requires_recirculation, data.obj, chosen_cache_capacity);

  spec_impl_t spec_impl(decide(ep, node, {{FCFS_CACHED_TABLE_CACHE_SIZE_PARAM, chosen_cache_capacity}}), new_ctx);

  const std::vector<const BDDNode *> ignore_nodes =
      get_nodes_to_speculatively_ignore(ep, pattern.map_get, map_coalescing_objs.value(), data.original_key);
  for (const BDDNode *op : ignore_nodes) {
    spec_impl.skip.insert(op->get_id());
  }
  spec_impl.recirculated = requires_recirculation;

  return spec_impl;
}

std::vector<impl_t> FCFSCachedTableReadInsertFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  pattern_t pattern;
  if (!is_read_insert_pattern(ep->get_ctx(), ep->get_bdd(), node, pattern)) {
    return {};
  }

  const fcfs_ct_data_t data = get_fcfs_ct_data(ep->get_ctx(), pattern.map_get, pattern.map_put);

  const std::optional<map_coalescing_objs_t> map_coalescing_objs = ep->get_ctx().get_map_coalescing_objs(data.obj);
  if (!map_coalescing_objs.has_value()) {
    return {};
  }

  if (!ep->get_ctx().can_impl_ds(map_coalescing_objs->map, DSImpl::Tofino_FCFSCachedTable) ||
      !ep->get_ctx().can_impl_ds(map_coalescing_objs->dchain, DSImpl::Tofino_FCFSCachedTable)) {
    return {};
  }

  if (was_ds_already_used(ep->get_leaf_ep_node_from_bdd_node(node), build_fcfs_ct_id(map_coalescing_objs->map))) {
    return {};
  }

  const symbol_t cached_insert_success            = symbol_manager->create_symbol("cached_insert_success", 32);
  const std::vector<u32> allowed_cache_capacities = enum_fcfs_ct_cache_capacities(data.capacity);

  std::vector<impl_t> impls;
  for (u32 cache_capacity : allowed_cache_capacities) {
    std::unique_ptr<EP> new_ep = concretize(ep, node, pattern, data, map_coalescing_objs.value(), cached_insert_success, cache_capacity);
    if (new_ep) {
      impl_t impl = implement(ep, node, std::move(new_ep), {{FCFS_CACHED_TABLE_CACHE_SIZE_PARAM, cache_capacity}});
      impls.push_back(std::move(impl));
    }
  }

  return impls;
}

std::unique_ptr<Module> FCFSCachedTableReadInsertFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  // TODO: implement this, but we don't actually use it now.
  return {};
}

} // namespace Tofino
} // namespace LibSynapse