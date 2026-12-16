#include <LibSynapse/Modules/Tofino/Ignore.h>
#include <LibSynapse/ExecutionPlan.h>

#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

bool can_ignore_vector_register_op(const Call *call_node) {
  const call_t &call = call_node->get_call();

  // Write operations are made on vector_return, not vector_borrow: unless a branch needs the
  // cell before then, which an ignored borrow would leave without it.
  if (call.function_name == "vector_borrow" && call_node->is_vector_write()) {
    return !call_node->is_vector_borrow_value_tested_before_return();
  }

  // Read operations are made on vector_borrow, not vector_return.
  if (call.function_name == "vector_return" && call_node->is_vector_read()) {
    return true;
  }

  if (call_node->is_vector_borrow_value_ignored()) {
    return true;
  }

  return false;
}

bool can_ignore_fcfs_ct_op(const Context &ctx, const call_t &call) {
  if (call.function_name != "dchain_free_index") {
    return false;
  }

  klee::ref<klee::Expr> dchain = call.args.at("chain").expr;
  const addr_t dchain_addr     = expr_addr_to_obj_addr(dchain);

  if (!ctx.check_ds_impl(dchain_addr, DSImpl::Tofino_FCFSCachedTable)) {
    return false;
  }

  return true;
}

bool can_ignore_fcfs_cs_op(const Context &ctx, const call_t &call) {
  if (call.function_name != "dchain_free_index") {
    return false;
  }

  klee::ref<klee::Expr> dchain = call.args.at("chain").expr;
  const addr_t dchain_addr     = expr_addr_to_obj_addr(dchain);

  if (!ctx.check_ds_impl(dchain_addr, DSImpl::Tofino_FCFSCachedSet)) {
    return false;
  }

  return true;
}

// We can ignore dchain_rejuvenate_index if the dchain is only used for
// linking a map with vectors. It doesn't even matter if the data structures
// are coalesced or not, we can freely ignore it regardless.
bool can_ignore_dchain_rejuvenation(const Context &ctx, const call_t &call) {
  if (call.function_name != "dchain_rejuvenate_index") {
    return false;
  }

  klee::ref<klee::Expr> chain = call.args.at("chain").expr;
  const addr_t chain_addr     = expr_addr_to_obj_addr(chain);

  if (ctx.check_ds_impl(chain_addr, DSImpl::Tofino_MapSetTable) || ctx.check_ds_impl(chain_addr, DSImpl::Tofino_FCFSCachedTable) ||
      ctx.check_ds_impl(chain_addr, DSImpl::Tofino_FCFSCachedSet) || ctx.check_ds_impl(chain_addr, DSImpl::Tofino_HeavyHitterTable)) {
    return true;
  }

  return false;
}

bool should_ignore(const Context &ctx, const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return false;
  }

  const Call *call_node = dynamic_cast<const Call *>(node);
  const call_t &call    = call_node->get_call();

  const std::unordered_set<std::string> functions_to_always_ignore{
      "expire_items_single_map", "tb_expire", "cms_periodic_cleanup", "bf_periodic_cleanup", "vector_periodic_clear",
  };

  if (functions_to_always_ignore.find(call.function_name) != functions_to_always_ignore.end()) {
    return true;
  }

  // A min/max of a borrowed cell that the return after it writes back is that return's register action.
  if (TofinoModuleFactory::is_absorbed_by_register_modification(ctx.get_target_ctx<TofinoContext>()->get_tna(), node)) {
    return true;
  }

  if (can_ignore_fcfs_ct_op(ctx, call)) {
    return true;
  }

  if (can_ignore_fcfs_cs_op(ctx, call)) {
    return true;
  }

  if (can_ignore_dchain_rejuvenation(ctx, call)) {
    return true;
  }

  if (can_ignore_vector_register_op(call_node)) {
    return true;
  }

  return false;
}
} // namespace

std::optional<spec_impl_t> IgnoreFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (!should_ignore(speculations.ctx, node)) {
    return {};
  }

  return spec_impl_t(decide(ep, node), speculations.ctx);
}

std::vector<impl_t> IgnoreFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  if (!should_ignore(ep->get_ctx(), node)) {
    return {};
  }

  Module *module  = new Ignore(node);
  EPNode *ep_node = new EPNode(module);

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> IgnoreFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  if (!should_ignore(ctx, node)) {
    return {};
  }

  return std::make_unique<Ignore>(node);
}

} // namespace Tofino
} // namespace LibSynapse