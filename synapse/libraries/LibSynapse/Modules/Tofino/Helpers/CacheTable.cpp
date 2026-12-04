#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/ExecutionPlan.h>

#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

namespace {

CacheTable *build_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();

  std::vector<bits_t> keys_sizes;
  for (klee::ref<klee::Expr> key : data.keys) {
    keys_sizes.push_back(key->getWidth());
  }

  const DS_ID id          = "cache_table_" + std::to_string(data.obj);
  const u8 digest_type    = tofino_ctx->get_tna().pipeline.get_used_digests() + 1;
  CacheTable *cache_table = new CacheTable(id, data.capacity, keys_sizes, digest_type);
  if (lookup) {
    cache_table->add_table(node->get_id());
  }

  if (!tofino_ctx->can_place(ep, node, cache_table)) {
    delete cache_table;
    cache_table = nullptr;
  }

  return cache_table;
}

CacheTable *get_cache_table(const EP *ep, const cache_table_data_t &data) {
  const TofinoContext *tofino_ctx    = ep->get_ctx().get_target_ctx<TofinoContext>();
  const std::unordered_set<DS *> &ds = tofino_ctx->get_data_structures().get_ds(data.obj);
  assert(ds.size() == 1 && "Expected exactly one DS");
  assert((*ds.begin())->type == DSType::CacheTable && "Unexpected type");
  return dynamic_cast<CacheTable *>(*ds.begin());
}

bool can_reuse_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  CacheTable *clone               = dynamic_cast<CacheTable *>(get_cache_table(ep, data)->clone());
  if (lookup && !clone->has_table(node->get_id())) {
    clone->add_table(node->get_id());
  }
  const bool can_place = tofino_ctx->can_place(ep, node, clone);
  delete clone;
  return can_place;
}

CacheTable *reuse_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  CacheTable *cache_table         = get_cache_table(ep, data);

  const bool new_table = lookup && !cache_table->has_table(node->get_id());
  if (new_table) {
    cache_table->add_table(node->get_id());
  }

  if (!tofino_ctx->can_place(ep, node, cache_table)) {
    if (new_table) {
      cache_table->remove_table(node->get_id());
    }
    return nullptr;
  }

  return cache_table;
}

} // namespace

CacheTable *TofinoModuleFactory::build_or_reuse_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup) {
  if (ep->get_ctx().check_ds_impl(data.obj, DSImpl::Tofino_CacheTable)) {
    return reuse_cache_table(ep, node, data, lookup);
  }
  return build_cache_table(ep, node, data, lookup);
}

bool TofinoModuleFactory::can_build_or_reuse_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup) {
  if (ep->get_ctx().check_ds_impl(data.obj, DSImpl::Tofino_CacheTable)) {
    return can_reuse_cache_table(ep, node, data, lookup);
  }

  CacheTable *cache_table = build_cache_table(ep, node, data, lookup);
  if (!cache_table) {
    return false;
  }

  delete cache_table;
  return true;
}

} // namespace Tofino
} // namespace LibSynapse
