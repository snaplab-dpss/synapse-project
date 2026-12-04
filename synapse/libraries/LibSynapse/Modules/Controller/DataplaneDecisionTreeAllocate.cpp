#include <LibSynapse/Modules/Controller/DataplaneDecisionTreeAllocate.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Controller {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

const Call *as_decision_tree_allocate(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "decision_tree_allocate" ? call_node : nullptr;
}

addr_t get_obj(const Call *call_node) { return expr_addr_to_obj_addr(call_node->get_call().args.at("tree_out").out); }

std::unique_ptr<DataplaneDecisionTreeAllocate> build(const Call *call_node) {
  return std::make_unique<DataplaneDecisionTreeAllocate>(call_node, get_obj(call_node));
}

} // namespace

std::optional<spec_impl_t> DataplaneDecisionTreeAllocateFactory::speculate(const EP *ep, const BDDNode *node,
                                                                           const speculations_t &speculations) const {
  // Allocations are not part of the search: the synthesizer asks create() for them.
  return {};
}

std::vector<impl_t> DataplaneDecisionTreeAllocateFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  // Allocations are not part of the search: the synthesizer asks create() for them.
  return {};
}

std::unique_ptr<Module> DataplaneDecisionTreeAllocateFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *call_node = as_decision_tree_allocate(node);
  if (!call_node || !ctx.check_ds_impl(get_obj(call_node), DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }
  return build(call_node);
}

} // namespace Controller
} // namespace LibSynapse
