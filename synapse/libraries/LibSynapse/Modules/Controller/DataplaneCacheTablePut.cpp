#include <LibSynapse/Modules/Controller/DataplaneCacheTablePut.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Controller {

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

addr_t get_obj(const Call *call_node) { return expr_addr_to_obj_addr(call_node->get_call().args.at("cache").expr); }

std::unique_ptr<DataplaneCacheTablePut> build(const Call *call_node) {
  const call_t &call = call_node->get_call();
  return std::make_unique<DataplaneCacheTablePut>(call_node, get_obj(call_node), call.args.at("key").in, call.args.at("value").expr);
}

} // namespace

std::optional<spec_impl_t> DataplaneCacheTablePutFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  const Call *call_node = as_cache_put(node);
  if (!call_node || !speculations.ctx.can_impl_ds(get_obj(call_node), DSImpl::Tofino_CacheTable)) {
    return {};
  }
  return spec_impl_t(decide(ep, node), speculations.ctx);
}

std::vector<impl_t> DataplaneCacheTablePutFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const Call *call_node = as_cache_put(node);
  if (!call_node || !ep->get_ctx().check_ds_impl(get_obj(call_node), DSImpl::Tofino_CacheTable)) {
    return {};
  }

  EPNode *ep_node = new EPNode(build(call_node).release());

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> DataplaneCacheTablePutFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *call_node = as_cache_put(node);
  if (!call_node || !ctx.check_ds_impl(get_obj(call_node), DSImpl::Tofino_CacheTable)) {
    return {};
  }
  return build(call_node);
}

} // namespace Controller
} // namespace LibSynapse
