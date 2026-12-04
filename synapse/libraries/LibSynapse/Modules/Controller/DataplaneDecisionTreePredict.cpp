#include <LibSynapse/Modules/Controller/DataplaneDecisionTreePredict.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Controller {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

const Call *as_decision_tree_predict(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "decision_tree_predict" ? call_node : nullptr;
}

addr_t get_obj(const Call *call_node) { return expr_addr_to_obj_addr(call_node->get_call().args.at("tree").expr); }

std::unique_ptr<DataplaneDecisionTreePredict> build(const Call *call_node) {
  const call_t &call = call_node->get_call();
  return std::make_unique<DataplaneDecisionTreePredict>(call_node, get_obj(call_node), call.args.at("features").in, call.ret);
}

} // namespace

std::optional<spec_impl_t> DataplaneDecisionTreePredictFactory::speculate(const EP *ep, const BDDNode *node,
                                                                          const speculations_t &speculations) const {
  const Call *call_node = as_decision_tree_predict(node);
  if (!call_node || !speculations.ctx.can_impl_ds(get_obj(call_node), DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }
  return spec_impl_t(decide(ep, node), speculations.ctx);
}

std::vector<impl_t> DataplaneDecisionTreePredictFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const Call *call_node = as_decision_tree_predict(node);
  if (!call_node || !ep->get_ctx().check_ds_impl(get_obj(call_node), DSImpl::Tofino_DecisionTreeTables)) {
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

std::unique_ptr<Module> DataplaneDecisionTreePredictFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *call_node = as_decision_tree_predict(node);
  if (!call_node || !ctx.check_ds_impl(get_obj(call_node), DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }
  return build(call_node);
}

} // namespace Controller
} // namespace LibSynapse
