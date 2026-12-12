#include <LibSynapse/Modules/Tofino/VectorRegisterTestAndUpdate.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

struct pattern_t {
  vector_register_data_t data;
  VectorRegisterLookupFactory::cell_comparison_t comparison;
  std::vector<const Call *> vector_returns;
};

std::optional<pattern_t> get_pattern(const Context &ctx, const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  const call_t &call        = vector_borrow->get_call();
  if (call.function_name != "vector_borrow") {
    return {};
  }

  const std::optional<VectorRegisterLookupFactory::cell_comparison_t> comparison =
      VectorRegisterLookupFactory::get_cell_comparison(ctx, vector_borrow);
  if (!comparison) {
    return {};
  }

  const std::vector<const Call *> vector_returns = vector_borrow->get_vector_returns_from_borrow();
  if (vector_returns.empty()) {
    return {};
  }

  // Every path stores the time the cell is compared with: the register takes one input for both.
  for (const Call *vector_return : vector_returns) {
    if (!vector_return->is_vector_write()) {
      return {};
    }
    klee::ref<klee::Expr> written = vector_return->get_call().args.at("value").in;
    if (!VectorRegisterLookupFactory::known_before_borrow(vector_borrow, written) ||
        !LibCore::solver_toolbox.are_exprs_always_equal(VectorRegisterLookupFactory::expand_computed_values(vector_borrow, written),
                                                        VectorRegisterLookupFactory::expand_computed_values(vector_borrow, comparison->time))) {
      return {};
    }
  }

  const addr_t obj           = expr_addr_to_obj_addr(call.args.at("vector").expr);
  const vector_config_t &cfg = ctx.get_vector_config(obj);

  const vector_register_data_t data = {
      .obj         = obj,
      .capacity    = static_cast<u32>(cfg.capacity),
      .index       = call.args.at("index").expr,
      .value       = call.extra_vars.at("borrowed_cell").second,
      .write_value = comparison->time,
      .actions     = {RegisterActionType::Read, RegisterActionType::Swap},
  };

  return pattern_t{data, *comparison, vector_returns};
}

} // namespace

bool VectorRegisterTestAndUpdateFactory::matches_pattern(const EP *ep, const BDDNode *node) {
  const std::optional<pattern_t> pattern = get_pattern(ep->get_ctx(), node);
  return pattern.has_value() && ep->get_ctx().can_impl_ds(pattern->data.obj, DSImpl::Tofino_VectorRegister);
}

std::optional<spec_impl_t> VectorRegisterTestAndUpdateFactory::speculate(const EP *ep, const BDDNode *node,
                                                                         const speculations_t &speculations) const {
  const std::optional<pattern_t> pattern = get_pattern(ep->get_ctx(), node);
  if (!pattern) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);

  if (!speculations.ctx.can_impl_ds(pattern->data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const std::unordered_set<DS_ID> deps = get_register_access_deps(ep, vector_borrow, {pattern->data.index, pattern->comparison.time});
  if (!can_build_or_reuse_vector_register(ep, vector_borrow, pattern->data, deps)) {
    return {};
  }

  // A register is touched once per pass: a second access is one more lap for this node's traffic.
  const bool requires_recirculation = was_ds_already_used(ep->get_leaf_ep_node_from_bdd_node(node), speculations, node, pattern->data.obj,
                                                          DSImpl::Tofino_VectorRegister, build_vector_register_id(pattern->data.obj));

  Context new_ctx = speculations.ctx;
  if (requires_recirculation) {
    new_ctx.get_mutable_perf_oracle().add_recirculated_traffic(
        ep->get_speculative_node_egress(new_ctx.get_profiler().get_hr(node), node, speculations));
  }
  new_ctx.save_ds_impl(node->get_id(), pattern->data.obj, DSImpl::Tofino_VectorRegister);

  spec_impl_t spec_impl(decide(ep, node), new_ctx);
  spec_impl.recirculated = requires_recirculation;
  for (const Call *vector_return : pattern->vector_returns) {
    spec_impl.skip.insert(vector_return->get_id());
  }
  return spec_impl;
}

std::vector<impl_t> VectorRegisterTestAndUpdateFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const std::optional<pattern_t> pattern = get_pattern(ep->get_ctx(), node);
  if (!pattern) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);

  if (!ep->get_ctx().can_impl_ds(pattern->data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const std::unordered_set<DS_ID> deps = get_register_access_deps(ep, node, {pattern->data.index, pattern->comparison.time});
  VectorRegister *vector_register      = build_or_reuse_vector_register(ep, vector_borrow, pattern->data, deps);
  if (!vector_register) {
    return {};
  }

  if (was_ds_already_used(ep->get_active_leaf().node, vector_register->id)) {
    return {};
  }

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  // The comparisons past the borrow stay in the BDD as they are (the profile is matched by its
  // conditions): the Ifs reading them substitute the flag (TofinoContext::substituted).
  // A symbol is known by its name: one per borrow.
  const symbol_t flag = symbol_manager->create_symbol("vector_compare__" + std::to_string(node->get_id()), 8);
  const VectorRegisterLookup::compared_t compared{pattern->comparison.time, pattern->comparison.bound, flag.expr};

  std::unique_ptr<BDD> new_bdd = std::make_unique<BDD>(*ep->get_bdd());
  dynamic_cast<Call *>(new_bdd->get_mutable_node_by_id(node->get_id()))->add_local_symbol(flag);
  for (const Call *vector_return : pattern->vector_returns) {
    new_bdd->delete_non_branch(vector_return->get_id());
  }
  const BDDNode *next = new_bdd->get_node_by_id(node->get_id())->get_next();
  new_ep->replace_bdd(std::move(new_bdd));

  klee::ref<klee::Expr> holds = LibCore::solver_toolbox.exprBuilder->Eq(flag.expr, LibCore::solver_toolbox.exprBuilder->Constant(1, 8));
  get_mutable_tofino_ctx(new_ep.get())->substitute_in_conditions(pattern->comparison.expr, holds);

  Module *module  = new VectorRegisterTestAndUpdate(node, vector_register->id, pattern->data.obj, pattern->data.index, pattern->data.value, compared);
  EPNode *ep_node = new EPNode(module);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), pattern->data.obj, DSImpl::Tofino_VectorRegister);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, pattern->data.obj, vector_register, deps);

  const EPLeaf leaf(ep_node, next);
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> VectorRegisterTestAndUpdateFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const std::optional<pattern_t> pattern = get_pattern(ctx, node);
  if (!pattern || !ctx.check_ds_impl(pattern->data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const std::unordered_set<DS *> ds = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_ds(pattern->data.obj);
  assert(ds.size() == 1);
  assert((*ds.begin())->type == DSType::VectorRegister);
  VectorRegister *vector_register = dynamic_cast<VectorRegister *>(*ds.begin());

  const VectorRegisterLookup::compared_t compared{pattern->comparison.time, pattern->comparison.bound, nullptr};
  return std::make_unique<VectorRegisterTestAndUpdate>(node, vector_register->id, pattern->data.obj, pattern->data.index, pattern->data.value,
                                                       compared);
}

} // namespace Tofino
} // namespace LibSynapse
