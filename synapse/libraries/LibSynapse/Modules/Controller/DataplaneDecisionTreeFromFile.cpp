#include <LibSynapse/Modules/Controller/DataplaneDecisionTreeFromFile.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Controller {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

const Call *as_decision_tree_from_file(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "decision_tree_from_file" ? call_node : nullptr;
}

addr_t get_obj(const Call *call_node) { return expr_addr_to_obj_addr(call_node->get_call().args.at("tree").expr); }

std::unique_ptr<DataplaneDecisionTreeFromFile> build(const Call *call_node) {
  const call_t &call = call_node->get_call();
  return std::make_unique<DataplaneDecisionTreeFromFile>(call_node, get_obj(call_node), call.args.at("fname").in);
}

} // namespace

std::optional<spec_impl_t> DataplaneDecisionTreeFromFileFactory::speculate(const EP *ep, const BDDNode *node,
                                                                           const speculations_t &speculations) const {
  // Allocations are not part of the search: the synthesizer asks create() for them.
  return {};
}

std::vector<impl_t> DataplaneDecisionTreeFromFileFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  // Allocations are not part of the search: the synthesizer asks create() for them.
  return {};
}

std::unique_ptr<Module> DataplaneDecisionTreeFromFileFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *call_node = as_decision_tree_from_file(node);
  if (!call_node || !ctx.check_ds_impl(get_obj(call_node), DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }
  return build(call_node);
}

} // namespace Controller
} // namespace LibSynapse
