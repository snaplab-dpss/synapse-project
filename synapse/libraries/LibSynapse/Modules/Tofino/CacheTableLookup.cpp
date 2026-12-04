#include <LibSynapse/Modules/Tofino/CacheTableLookup.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

const Call *as_cache_get(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "cache_get" ? call_node : nullptr;
}

cache_table_data_t get_cache_table_data(const Context &ctx, const Call *cache_get) {
  const call_t &call = cache_get->get_call();

  klee::ref<klee::Expr> key = call.args.at("key").in;
  const addr_t obj          = expr_addr_to_obj_addr(call.args.at("cache").expr);

  return {
      .obj          = obj,
      .capacity     = static_cast<u32>(ctx.get_cache_config(obj).capacity),
      .original_key = key,
      .keys         = Table::build_keys(key, ctx.get_expr_structs()),
      .value        = call.args.at("value_out").out,
      .hit          = cache_get->get_local_symbol("cache_has_this_key"),
  };
}

} // namespace

std::optional<spec_impl_t> CacheTableLookupFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  const Call *cache_get = as_cache_get(node);
  if (!cache_get) {
    return {};
  }

  const cache_table_data_t data = get_cache_table_data(ep->get_ctx(), cache_get);

  if (!speculations.ctx.can_impl_ds(data.obj, DSImpl::Tofino_CacheTable)) {
    return {};
  }

  if (!can_build_or_reuse_cache_table(ep, node, data, true)) {
    return {};
  }

  Context new_ctx = speculations.ctx;
  new_ctx.save_ds_impl(node->get_id(), data.obj, DSImpl::Tofino_CacheTable);

  return spec_impl_t(decide(ep, node), new_ctx);
}

std::vector<impl_t> CacheTableLookupFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const Call *cache_get = as_cache_get(node);
  if (!cache_get) {
    return {};
  }

  const cache_table_data_t data = get_cache_table_data(ep->get_ctx(), cache_get);

  if (!ep->get_ctx().can_impl_ds(data.obj, DSImpl::Tofino_CacheTable)) {
    return {};
  }

  CacheTable *cache_table = build_or_reuse_cache_table(ep, node, data, true);
  if (!cache_table) {
    return {};
  }

  Module *module  = new CacheTableLookup(node, cache_table->id, data.obj, data.original_key, data.keys, data.value, *data.hit);
  EPNode *ep_node = new EPNode(module);

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), data.obj, DSImpl::Tofino_CacheTable);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, data.obj, cache_table);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> CacheTableLookupFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *cache_get = as_cache_get(node);
  if (!cache_get) {
    return {};
  }

  const cache_table_data_t data = get_cache_table_data(ctx, cache_get);

  if (!ctx.check_ds_impl(data.obj, DSImpl::Tofino_CacheTable)) {
    return {};
  }

  const CacheTable *cache_table = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_single_ds<CacheTable>(data.obj);

  return std::make_unique<CacheTableLookup>(node, cache_table->id, data.obj, data.original_key, data.keys, data.value, *data.hit);
}

} // namespace Tofino
} // namespace LibSynapse
