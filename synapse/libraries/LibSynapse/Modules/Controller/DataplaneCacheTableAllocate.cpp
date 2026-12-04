#include <LibSynapse/Modules/Controller/DataplaneCacheTableAllocate.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Controller {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

const Call *as_cache_allocate(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "cache_allocate" ? call_node : nullptr;
}

addr_t get_obj(const Call *call_node) { return expr_addr_to_obj_addr(call_node->get_call().args.at("cache_out").out); }

std::unique_ptr<DataplaneCacheTableAllocate> build(const Call *call_node) {
  const call_t &call = call_node->get_call();
  return std::make_unique<DataplaneCacheTableAllocate>(call_node, get_obj(call_node), call.args.at("capacity").expr, call.args.at("key_size").expr);
}

} // namespace

std::optional<spec_impl_t> DataplaneCacheTableAllocateFactory::speculate(const EP *ep, const BDDNode *node,
                                                                         const speculations_t &speculations) const {
  // Allocations are not part of the search: the synthesizer asks create() for them.
  return {};
}

std::vector<impl_t> DataplaneCacheTableAllocateFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  // Allocations are not part of the search: the synthesizer asks create() for them.
  return {};
}

std::unique_ptr<Module> DataplaneCacheTableAllocateFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *call_node = as_cache_allocate(node);
  if (!call_node || !ctx.check_ds_impl(get_obj(call_node), DSImpl::Tofino_CacheTable)) {
    return {};
  }
  return build(call_node);
}

} // namespace Controller
} // namespace LibSynapse
