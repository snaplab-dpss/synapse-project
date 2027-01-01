#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/ExecutionPlan.h>

#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

namespace {

constexpr bits_t KEY_COPY_BITS = 64;
constexpr bits_t COUNTER_BITS  = 32;

CountMinSketch *build_cms(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 width, u32 height) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();

  const DS_ID id                     = TofinoModuleFactory::build_cms_id(obj);
  const tna_properties_t &properties = tofino_ctx->get_tna().tna_config.properties;

  std::vector<bits_t> keys_sizes;
  for (klee::ref<klee::Expr> key : keys) {
    keys_sizes.push_back(key->getWidth());
  }

  CountMinSketch *cms = new CountMinSketch(properties, id, keys_sizes, width, height);

  if (!tofino_ctx->can_place(ep, node, cms)) {
    delete cms;
    cms = nullptr;
  }

  return cms;
}

CountMinSketch *reuse_cms(const EP *ep, const BDDNode *node, addr_t obj) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();

  if (!tofino_ctx->get_data_structures().has(obj)) {
    return nullptr;
  }

  const std::unordered_set<DS *> &ds = tofino_ctx->get_data_structures().get_ds(obj);

  assert(ds.size() == 1 && "Invalid number of DS");
  assert((*ds.begin())->type == DSType::CountMinSketch && "Invalid DS type");

  CountMinSketch *cms = dynamic_cast<CountMinSketch *>(*ds.begin());

  if (!tofino_ctx->can_place(ep, node, cms)) {
    return nullptr;
  }

  return cms;
}

} // namespace

DS_ID TofinoModuleFactory::build_cms_id(addr_t obj) { return "cms_" + std::to_string(obj); }

bool TofinoModuleFactory::can_build_or_reuse_cms(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys,
                                                 u32 width, u32 height) {
  CountMinSketch *cms = nullptr;

  const Context &ctx  = ep->get_ctx();
  bool already_placed = ctx.check_ds_impl(obj, DSImpl::Tofino_CountMinSketch);

  if (already_placed) {
    const TofinoContext *tofino_ctx    = ctx.get_target_ctx<TofinoContext>();
    const std::unordered_set<DS *> &ds = tofino_ctx->get_data_structures().get_ds(obj);

    assert(ds.size() == 1 && "Invalid number of DS");
    assert((*ds.begin())->type == DSType::CountMinSketch && "Invalid DS type");

    cms = dynamic_cast<CountMinSketch *>(*ds.begin());

    if (!tofino_ctx->can_place(ep, node, cms)) {
      cms = nullptr;
      return false;
    }

    if (cms->width != width || cms->height != height) {
      return false;
    }

    return true;
  }

  cms = build_cms(ep, node, obj, keys, width, height);

  if (!cms) {
    return false;
  }

  delete cms;
  return true;
}

CountMinSketch *TofinoModuleFactory::build_or_reuse_cms(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys,
                                                        u32 width, u32 height) {
  CountMinSketch *cms = nullptr;

  if (ep->get_ctx().check_ds_impl(obj, DSImpl::Tofino_CountMinSketch)) {
    cms = reuse_cms(ep, node, obj);
  } else {
    cms = build_cms(ep, node, obj, keys, width, height);
  }

  return cms;
}

bool TofinoModuleFactory::place_cms(EP *ep, const BDDNode *node, addr_t obj, CountMinSketch *cms, bool queried) {
  TofinoContext *tofino_ctx      = get_mutable_tofino_ctx(ep);
  std::unordered_set<DS_ID> deps = TofinoContext::get_stateful_deps(ep, node);

  const std::optional<DS_ID> key = tofino_ctx->place_step(build_count_min_sketch_key_step_id(cms->id, node->get_id()), KEY_COPY_BITS, deps);
  if (!key) {
    return false;
  }
  deps.insert(*key);

  if (!tofino_ctx->can_place(ep, node, cms, deps)) {
    return false;
  }
  tofino_ctx->place(ep, node, obj, cms, deps);
  if (!queried) {
    return true;
  }

  std::unordered_set<DS_ID> reduced;
  for (const Register &row : cms->rows) {
    reduced.insert(row.id);
  }
  for (u32 i = 1; i + 1 < cms->height; i++) {
    const std::optional<DS_ID> step =
        tofino_ctx->place_step(build_count_min_sketch_min_step_id(cms->id, node->get_id()) + "_" + std::to_string(i), COUNTER_BITS, reduced);
    if (!step) {
      return false;
    }
    reduced = {*step};
  }
  return tofino_ctx->place_step(build_count_min_sketch_min_step_id(cms->id, node->get_id()), COUNTER_BITS, reduced).has_value();
}

} // namespace Tofino
} // namespace LibSynapse