#include <LibSynapse/Modules/Tofino/VectorRegisterLookup.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterSplitReadWrite.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterReadConditionalUpdateSingleAction.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterReadConditionalIncrement.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterConditionalUpdate.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterTestAndUpdate.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibBDD/Unroll.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Branch;
using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

struct comparison_t {
  klee::ref<klee::Expr> expr; // Ult(Sub(time, value), bound), as the BDD writes it
  klee::ref<klee::Expr> time;
  u64 bound;
};

// Whether `expr` reads `array` only inside comparisons `time - value < bound` (a constant bound,
// `time` not the cell), all of them one comparison, recorded in `found`.
bool reads_only_compared(klee::ref<klee::Expr> expr, klee::ref<klee::Expr> value, const std::string &array, std::optional<comparison_t> &found) {
  if (expr.isNull()) {
    return true;
  }
  if (expr->getKind() == klee::Expr::Ult && expr->getKid(0)->getKind() == klee::Expr::Sub && LibCore::is_constant(expr->getKid(1)) &&
      expr->getKid(0)->getKid(1)->compare(*value) == 0 && !LibCore::expr_reads_symbol(expr->getKid(0)->getKid(0), array)) {
    const comparison_t comparison{expr, expr->getKid(0)->getKid(0), LibCore::solver_toolbox.value_from_expr(expr->getKid(1))};
    if (found && found->expr->compare(*expr) != 0) {
      return false;
    }
    found = comparison;
    return true;
  }
  if (expr->getKind() == klee::Expr::Read) {
    return llvm::dyn_cast<klee::ReadExpr>(expr.get())->updates.root->name != array;
  }
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    if (!reads_only_compared(expr->getKid(i), value, array, found)) {
      return false;
    }
  }
  return true;
}

// `time` in terms of what is known before the borrow: a value an arithmetic call computes between
// the borrow and the comparison (e.g. `now >> 10`) is that call's computation, which
// the register's input can do as well. Empty if something else it reads is not known yet.
std::optional<klee::ref<klee::Expr>> known_before(const Call *vector_borrow, klee::ref<klee::Expr> time) {
  const Symbols before = vector_borrow->get_prev_symbols();
  for (const BDDNode *n = vector_borrow->get_next(); n && n->get_type() == BDDNodeType::Call; n = n->get_next()) {
    const call_t &call = dynamic_cast<const Call *>(n)->get_call();
    std::string symbol;
    if (!LibBDD::is_unrolled_op(call) || call.ret.isNull() || !LibCore::is_readLSB(call.ret, symbol)) {
      continue;
    }
    std::string read;
    if (LibCore::is_readLSB(time, read) && read == symbol && time->getWidth() <= call.ret->getWidth()) {
      time = klee::ExtractExpr::create(LibBDD::unrolled_op_value(call), 0, time->getWidth());
    }
  }
  // Unknown: what a node past the borrow produces. The rest the borrow's path produced, or the
  // program has from the start (the packet, its arrival time).
  std::unordered_set<std::string> produced_after;
  vector_borrow->get_next()->visit_nodes([&](const BDDNode *n) {
    if (n->get_type() == BDDNodeType::Call) {
      for (const symbol_t &symbol : dynamic_cast<const Call *>(n)->get_local_symbols().get()) {
        produced_after.insert(symbol.name);
      }
    }
    return BDDNodeVisitAction::Continue;
  });
  for (const std::string &name : symbol_t::get_symbols_names(time)) {
    if (produced_after.contains(name) && !before.has(name)) {
      return {};
    }
  }
  return time;
}

// The comparison the program makes of the cell borrowed at `node`, when that is all it does with
// it past the borrow (besides returning it unchanged), on 32 bits, of a time known before the
// borrow (e.g. "updated less than a timeout ago").
std::optional<comparison_t> compared_cell(const Call *vector_borrow, const vector_register_data_t &data) {
  const std::string array = vector_borrow->get_local_symbol("vector_data").name;
  if (data.value->getWidth() != 32 || !vector_borrow->get_next()) {
    return {};
  }

  std::optional<comparison_t> found;
  bool only_compared = true;
  vector_borrow->get_next()->visit_nodes([&](const BDDNode *n) {
    if (n->get_type() == BDDNodeType::Branch) {
      only_compared &= reads_only_compared(dynamic_cast<const Branch *>(n)->get_condition(), data.value, array, found);
    } else if (n->get_type() == BDDNodeType::Call) {
      const call_t &call            = dynamic_cast<const Call *>(n)->get_call();
      const bool returned_unchanged = call.function_name == "vector_return" && expr_addr_to_obj_addr(call.args.at("vector").expr) == data.obj &&
                                      !call.args.at("value").in.isNull() && call.args.at("value").in->compare(*data.value) == 0;
      for (const auto &[name, arg] : call.args) {
        if (returned_unchanged && name == "value") {
          continue;
        }
        only_compared &=
            !LibCore::expr_reads_symbol(arg.expr, array) && !LibCore::expr_reads_symbol(arg.in, array) && !LibCore::expr_reads_symbol(arg.out, array);
      }
      only_compared &= !LibCore::expr_reads_symbol(call.ret, array);
    }
    return only_compared ? BDDNodeVisitAction::Continue : BDDNodeVisitAction::Stop;
  });

  if (!only_compared || !found || found->time->getWidth() != 32) {
    return {};
  }
  const std::optional<klee::ref<klee::Expr>> time = known_before(vector_borrow, found->time);
  if (!time) {
    return {};
  }
  found->time = *time;
  return found;
}

vector_register_data_t get_vector_register_data(const Context &ctx, const Call *node) {
  const call_t &call = node->get_call();

  klee::ref<klee::Expr> obj_expr = call.args.at("vector").expr;
  klee::ref<klee::Expr> index    = call.args.at("index").expr;
  klee::ref<klee::Expr> value    = call.extra_vars.at("borrowed_cell").second;

  const addr_t obj = expr_addr_to_obj_addr(obj_expr);

  const vector_config_t &cfg = ctx.get_vector_config(obj);

  const vector_register_data_t vector_register_data = {
      .obj         = obj,
      .capacity    = static_cast<u32>(cfg.capacity),
      .index       = index,
      .value       = value,
      .write_value = nullptr,
      .actions     = {RegisterActionType::Read, RegisterActionType::Swap},
  };

  return vector_register_data;
}

// A conditional-write borrow (read + conditional register write) is handled as a unit
// by VectorRegisterSplitReadWrite, ...ReadConditionalUpdateSingleAction, ...ReadConditionalIncrement or
// ...ConditionalUpdate when one of them
// matches the pattern; claiming such a borrow as a plain read would then orphan the
// write (dead-ended tied winners). When NONE of them matches (e.g. a port
// counter: increment gated by the register's own value AND a symbol generated after
// the borrow), the plain read + a separate VectorRegisterUpdate (with a recirculation)
// is the only Tofino lowering, so the read must stay claimable here.
bool fused_module_claims_conditional_write(const EP *ep, const BDDNode *node) {
  if (VectorRegisterConditionalUpdateFactory::matches_pattern(ep, node) || VectorRegisterTestAndUpdateFactory::matches_pattern(ep, node)) {
    return true;
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  if (!vector_borrow->get_vector_conditional_write_data().has_value()) {
    return false;
  }
  return VectorRegisterSplitReadWriteFactory::matches_pattern(ep, node) ||
         VectorRegisterReadConditionalUpdateSingleActionFactory::matches_pattern(ep, node) ||
         VectorRegisterReadConditionalIncrementFactory::matches_pattern(ep, node);
}

} // namespace

std::optional<VectorRegisterLookupFactory::cell_comparison_t> VectorRegisterLookupFactory::get_cell_comparison(const Context &ctx,
                                                                                                               const Call *vector_borrow) {
  const std::optional<comparison_t> comparison = compared_cell(vector_borrow, get_vector_register_data(ctx, vector_borrow));
  if (!comparison) {
    return {};
  }
  return cell_comparison_t{comparison->expr, comparison->time, comparison->bound};
}

std::optional<klee::ref<klee::Expr>> VectorRegisterLookupFactory::known_before_borrow(const Call *vector_borrow, klee::ref<klee::Expr> expr) {
  return known_before(vector_borrow, expr);
}

klee::ref<klee::Expr> VectorRegisterLookupFactory::expand_computed_values(const Call *vector_borrow, klee::ref<klee::Expr> expr) {
  if (const std::optional<klee::ref<klee::Expr>> known = known_before(vector_borrow, expr)) {
    expr = *known;
  }
  for (const BDDNode *n = vector_borrow->get_prev(); n; n = n->get_prev()) {
    if (n->get_type() != BDDNodeType::Call) {
      continue;
    }
    const call_t &call = dynamic_cast<const Call *>(n)->get_call();
    if (!LibBDD::is_unrolled_op(call) || call.ret.isNull()) {
      continue;
    }
    std::string symbol;
    if (LibCore::is_readLSB(call.ret, symbol)) {
      expr = LibCore::replace_symbol_reads(expr, symbol, LibBDD::unrolled_op_value(call));
    }
  }
  return expr;
}

std::optional<spec_impl_t> VectorRegisterLookupFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  const call_t &call        = vector_borrow->get_call();

  if (call.function_name != "vector_borrow") {
    return {};
  }

  if (fused_module_claims_conditional_write(ep, node)) {
    return {};
  }

  const vector_register_data_t vector_register_data = get_vector_register_data(ep->get_ctx(), vector_borrow);

  if (!speculations.ctx.can_impl_ds(vector_register_data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  std::vector<klee::ref<klee::Expr>> reads{vector_register_data.index};
  if (const std::optional<comparison_t> comparison = compared_cell(vector_borrow, vector_register_data)) {
    reads.push_back(comparison->time);
  }
  const std::unordered_set<DS_ID> deps = get_register_access_deps(ep, vector_borrow, reads);
  if (!can_build_or_reuse_vector_register(ep, vector_borrow, vector_register_data, deps)) {
    return {};
  }

  // A register is touched once per pass: a second access is one more lap for this node's traffic.
  const bool requires_recirculation = was_ds_already_used(ep->get_leaf_ep_node_from_bdd_node(node), speculations, node, vector_register_data.obj,
                                                          DSImpl::Tofino_VectorRegister, build_vector_register_id(vector_register_data.obj));

  Context new_ctx = speculations.ctx;
  if (requires_recirculation) {
    new_ctx.get_mutable_perf_oracle().add_recirculated_traffic(
        ep->get_speculative_node_egress(new_ctx.get_profiler().get_hr(node), node, speculations));
  }
  new_ctx.save_ds_impl(node->get_id(), vector_register_data.obj, DSImpl::Tofino_VectorRegister);

  spec_impl_t spec_impl(decide(ep, node), new_ctx);
  spec_impl.recirculated = requires_recirculation;
  return spec_impl;
}

std::vector<impl_t> VectorRegisterLookupFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *call_node = dynamic_cast<const Call *>(node);
  const call_t &call    = call_node->get_call();

  if (call.function_name != "vector_borrow") {
    return {};
  }

  if (fused_module_claims_conditional_write(ep, node)) {
    return {};
  }

  const vector_register_data_t vector_register_data = get_vector_register_data(ep->get_ctx(), call_node);

  if (!ep->get_ctx().can_impl_ds(vector_register_data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const std::optional<comparison_t> comparison = compared_cell(call_node, vector_register_data);

  std::vector<klee::ref<klee::Expr>> reads{vector_register_data.index};
  if (comparison) {
    reads.push_back(comparison->time);
  }
  const std::unordered_set<DS_ID> deps = get_register_access_deps(ep, node, reads);
  VectorRegister *vector_register      = build_or_reuse_vector_register(ep, call_node, vector_register_data, deps);

  if (!vector_register) {
    return {};
  }

  if (was_ds_already_used(ep->get_active_leaf().node, vector_register->id)) {
    return {};
  }

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  std::optional<VectorRegisterLookup::compared_t> compared;
  if (comparison) {
    // The comparisons past the borrow are tests of the flag the register hands back, a symbol of
    // the borrow's own: the BDD keeps them as they are (the profile is matched by its conditions),
    // the Ifs reading them substitute the flag (TofinoContext::substituted).
    const symbol_t flag = symbol_manager->create_symbol("vector_compare", 8);
    compared            = VectorRegisterLookup::compared_t{comparison->time, comparison->bound, flag.expr};

    std::unique_ptr<BDD> bdd = std::make_unique<BDD>(*ep->get_bdd());
    dynamic_cast<Call *>(bdd->get_mutable_node_by_id(node->get_id()))->add_local_symbol(flag);
    new_ep->replace_bdd(std::move(bdd));
    klee::ref<klee::Expr> holds = LibCore::solver_toolbox.exprBuilder->Eq(flag.expr, LibCore::solver_toolbox.exprBuilder->Constant(1, 8));
    get_mutable_tofino_ctx(new_ep.get())->substitute_in_conditions(comparison->expr, holds);
  }

  Module *module =
      new VectorRegisterLookup(node, vector_register->id, vector_register_data.obj, vector_register_data.index, vector_register_data.value, compared);
  EPNode *ep_node = new EPNode(module);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), vector_register_data.obj, DSImpl::Tofino_VectorRegister);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, vector_register_data.obj, vector_register, deps);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> VectorRegisterLookupFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *call_node = dynamic_cast<const Call *>(node);
  const call_t &call    = call_node->get_call();

  if (call.function_name != "vector_borrow") {
    return {};
  }

  const vector_register_data_t vector_register_data = get_vector_register_data(ctx, call_node);

  if (!ctx.check_ds_impl(vector_register_data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const std::unordered_set<DS *> ds = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_ds(vector_register_data.obj);
  assert(ds.size() == 1);
  assert((*ds.begin())->type == DSType::VectorRegister);
  VectorRegister *vector_register = dynamic_cast<VectorRegister *>(*ds.begin());

  return std::make_unique<VectorRegisterLookup>(node, vector_register->id, vector_register_data.obj, vector_register_data.index,
                                                vector_register_data.value);
}

} // namespace Tofino
} // namespace LibSynapse