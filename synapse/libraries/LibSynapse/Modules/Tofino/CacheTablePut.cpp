#include <LibSynapse/Modules/Tofino/CacheTablePut.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

const Call *as_cache_put(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "cache_put" ? call_node : nullptr;
}

cache_table_data_t get_cache_table_data(const Context &ctx, const Call *cache_put) {
  const call_t &call = cache_put->get_call();

  klee::ref<klee::Expr> key = call.args.at("key").in;
  const addr_t obj          = expr_addr_to_obj_addr(call.args.at("cache").expr);

  return {
      .obj          = obj,
      .capacity     = static_cast<u32>(ctx.get_cache_config(obj).capacity),
      .original_key = key,
      .keys         = Table::build_keys(key, ctx.get_expr_structs()),
      .value        = call.args.at("value").expr,
      .hit          = {},
  };
}

// The puts right after `put` into the same cache with the same value whose keys are its key's
// fields in another order (e.g. a flow's two directions): one digest carries what they all
// need, and the controller makes their keys from it (CacheTable::derived_keys). Each such key as
// the indices of `data`'s key fields it is made of, and the puts' nodes.
struct following_puts_t {
  std::vector<std::vector<u32>> keys;
  std::vector<const Call *> puts;
};

following_puts_t get_following_puts(const Context &ctx, const Call *put, const cache_table_data_t &data) {
  following_puts_t following;
  for (const BDDNode *next = put->get_next(); next; next = next->get_next()) {
    const Call *other = as_cache_put(next);
    if (!other) {
      break;
    }
    const cache_table_data_t other_data = get_cache_table_data(ctx, other);
    if (other_data.obj != data.obj || !LibCore::solver_toolbox.are_exprs_always_equal(other_data.value, data.value)) {
      break;
    }
    std::vector<u32> fields;
    for (klee::ref<klee::Expr> field : other_data.keys) {
      for (u32 i = 0; i < data.keys.size(); i++) {
        if (data.keys[i]->getWidth() == field->getWidth() && LibCore::solver_toolbox.are_exprs_always_equal(data.keys[i], field)) {
          fields.push_back(i);
          break;
        }
      }
    }
    if (fields.size() != other_data.keys.size()) {
      break;
    }
    following.keys.push_back(fields);
    following.puts.push_back(other);
  }
  return following;
}

} // namespace

std::optional<spec_impl_t> CacheTablePutFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  const Call *cache_put = as_cache_put(node);
  if (!cache_put) {
    return {};
  }

  const cache_table_data_t data = get_cache_table_data(ep->get_ctx(), cache_put);

  if (!speculations.ctx.can_impl_ds(data.obj, DSImpl::Tofino_CacheTable)) {
    return {};
  }

  if (!can_build_or_reuse_cache_table(ep, node, data, false)) {
    return {};
  }

  Context new_ctx = speculations.ctx;
  new_ctx.save_ds_impl(node->get_id(), data.obj, DSImpl::Tofino_CacheTable);

  return spec_impl_t(decide(ep, node), new_ctx);
}

std::vector<impl_t> CacheTablePutFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const Call *cache_put = as_cache_put(node);
  if (!cache_put) {
    return {};
  }

  const cache_table_data_t data = get_cache_table_data(ep->get_ctx(), cache_put);

  if (!ep->get_ctx().can_impl_ds(data.obj, DSImpl::Tofino_CacheTable)) {
    return {};
  }

  CacheTable *cache_table = build_or_reuse_cache_table(ep, node, data, false);
  if (!cache_table) {
    return {};
  }

  // Every put into the cache goes through its one digest, so all of them must derive the same keys.
  const following_puts_t following = get_following_puts(ep->get_ctx(), cache_put, data);
  if (cache_table->derived_keys && *cache_table->derived_keys != following.keys) {
    return decline("another put into this cache derives other keys from the digest");
  }

  Module *module  = new CacheTablePut(node, cache_table->id, data.obj, data.keys, data.value);
  EPNode *ep_node = new EPNode(module);

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), data.obj, DSImpl::Tofino_CacheTable);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, data.obj, cache_table);
  if (!cache_table->derived_keys) {
    tofino_ctx->set_cache_table_derived_keys(cache_table->id, following.keys);
  }

  // The following puts are this one's: their nodes go.
  const BDDNode *next = node->get_next();
  std::unique_ptr<BDD> new_bdd;
  EP::translation_data_t taken_over{.reordered_node = nullptr, .next_nodes_translator = {}, .processed_nodes_translator = {}};
  if (!following.puts.empty()) {
    new_bdd              = std::make_unique<BDD>(*new_ep->get_bdd());
    const BDDNode *after = following.puts.back()->get_next();
    for (const Call *put : following.puts) {
      taken_over.processed_nodes_translator[put->get_id()] = node->get_id();
      new_bdd->delete_non_branch(put->get_id());
    }
    next = after ? new_bdd->get_node_by_id(after->get_id()) : nullptr;
  }

  const EPLeaf leaf(ep_node, next);
  new_ep->process_leaf(ep_node, {leaf});
  if (new_bdd) {
    new_ep->replace_bdd(std::move(new_bdd), taken_over);
  }

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> CacheTablePutFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *cache_put = as_cache_put(node);
  if (!cache_put) {
    return {};
  }

  const cache_table_data_t data = get_cache_table_data(ctx, cache_put);

  if (!ctx.check_ds_impl(data.obj, DSImpl::Tofino_CacheTable)) {
    return {};
  }

  const CacheTable *cache_table = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_single_ds<CacheTable>(data.obj);

  return std::make_unique<CacheTablePut>(node, cache_table->id, data.obj, data.keys, data.value);
}

} // namespace Tofino
} // namespace LibSynapse
