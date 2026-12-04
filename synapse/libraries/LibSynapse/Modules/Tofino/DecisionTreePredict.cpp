#include <LibSynapse/Modules/Tofino/DecisionTreePredict.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

namespace {

const Call *as_decision_tree_predict(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  return call_node->get_call().function_name == "decision_tree_predict" ? call_node : nullptr;
}

// Every feature must be readable in the data plane here.
bool features_available(const BDDNode *node, const decision_tree_data_t &data) {
  for (klee::ref<klee::Expr> feature : data.features) {
    if (TofinoModuleFactory::reads_pending_write_borrow_value(node, feature)) {
      return false;
    }
  }
  return true;
}

std::string load_op_id(const BDDNode *node) { return "decision_tree_load_" + std::to_string(node->get_id()); }

// The load: one action setting the number of the tree and copying each feature's value into the
// feature tables' keys (TofinoSynthesizer, DecisionTreePredict). It is a table of its own, and the
// feature tables match what it wrote, so they come a stage after it. It waits for the features and
// for the guards the prediction does not run ahead of (`skipped`).
std::optional<DS_ID> place_load(TofinoModuleFactory::ComputeStepBuilder &builder, const EP *ep, const Call *predict, const decision_tree_data_t &data,
                                const std::unordered_set<bdd_node_id_t> &skipped, const speculations_t *speculations) {
  std::unordered_set<DS_ID> deps = TofinoContext::get_control_deps(ep, predict, speculations, skipped);
  for (klee::ref<klee::Expr> feature : data.features) {
    const std::unordered_set<DS_ID> producers =
        speculations ? TofinoContext::get_dataflow_deps(ep, predict, feature, *speculations) : TofinoContext::get_dataflow_deps(ep, predict, feature);
    deps.insert(producers.begin(), producers.end());
  }
  return builder.place({.id      = load_op_id(predict),
                        .kind    = ComputeOpKind::ALU,
                        .width   = DecisionTreeTables::TREE_BITS,
                        .fn      = "", // never shared with another path's
                        .args    = data.features,
                        .out     = nullptr,
                        .in_hash = false},
                       deps);
}

} // namespace

std::optional<spec_impl_t> DecisionTreePredictFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  const Call *predict = as_decision_tree_predict(node);
  if (!predict) {
    return {};
  }

  const decision_tree_data_t data = get_decision_tree_data(ep->get_ctx(), predict);

  if (!speculations.ctx.can_impl_ds(data.obj, DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }

  // The tables only match what the load writes: wherever they fit after it.
  if (!features_available(node, data) || !can_build_or_reuse_decision_tree_tables(ep, node, data, std::unordered_set<DS_ID>{})) {
    return {};
  }

  const std::unordered_set<bdd_node_id_t> skipped = get_ifs_skipped_by_prediction(ep, node, data, &speculations);
  std::optional<spec_impl_t> spec                 = speculate_compute_step(
                      ep, node, [&](ComputeStepBuilder &builder) { return place_load(builder, ep, predict, data, skipped, &speculations); }, speculations);
  if (!spec) {
    return {};
  }
  // Not a step of a run of arithmetic: nothing is appended to the load's action.
  spec->compute_step = false;
  spec->compute_actions.clear();
  spec->ctx.save_ds_impl(node->get_id(), data.obj, DSImpl::Tofino_DecisionTreeTables);
  return spec;
}

std::vector<impl_t> DecisionTreePredictFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const Call *predict = as_decision_tree_predict(node);
  if (!predict) {
    return {};
  }

  const decision_tree_data_t data = get_decision_tree_data(ep->get_ctx(), predict);

  if (!ep->get_ctx().can_impl_ds(data.obj, DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }

  if (!features_available(node, data)) {
    return decline("a feature is not readable here yet");
  }

  const std::unordered_set<bdd_node_id_t> skipped = get_ifs_skipped_by_prediction(ep, node, data, nullptr);
  std::string why;
  std::optional<compute_step_t> step = implement_compute_step(
      ep, node, [&](ComputeStepBuilder &builder) { return place_load(builder, ep, predict, data, skipped, nullptr); }, &why);
  if (!step) {
    return decline(why.empty() ? "no stage for the load of the tree's keys" : why);
  }
  std::unique_ptr<EP> new_ep = std::move(step->ep);

  // A lookup: no state of the data plane is read or written, so the tables wait for nothing but
  // the keys the load writes (it waits for the features and the guards).
  const std::unordered_set<DS_ID> deps{step->action_id};
  DecisionTreeTables *tables = build_or_reuse_decision_tree_tables(new_ep.get(), node, data, deps);
  if (!tables) {
    return decline("the tree's tables cannot be placed");
  }

  Module *module  = new DecisionTreePredict(node, tables->id, data.obj, data.features, data.prediction, step->action_id);
  EPNode *ep_node = new EPNode(module);

  // A prediction is the value of a leaf. When the leaves hold small non-negative values, the
  // conditions past the prediction read it at the width those take: compared whole it is a 32-bit
  // comparison, lowered to subtractions ahead of the gateway (the If narrows a comparison of a
  // widened value).
  const decision_tree_config_t &cfg = ep->get_ctx().get_decision_tree_config(data.obj);
  const bits_t width                = data.prediction->getWidth();
  if (cfg.min_value && cfg.max_value && *cfg.min_value >= 0) {
    const bits_t bits = *cfg.max_value < (1 << 8) ? 8 : *cfg.max_value < (1 << 16) ? 16 : width;
    if (bits < width) {
      get_mutable_tofino_ctx(new_ep.get())
          ->substitute_in_conditions(data.prediction, klee::ZExtExpr::create(klee::ExtractExpr::create(data.prediction, 0, bits), width));
    }
  }

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), data.obj, DSImpl::Tofino_DecisionTreeTables);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, data.obj, tables, deps);
  for (const DecisionTreeTables::tree_t &tree : tables->trees) {
    tofino_ctx->share(tree.obj, tables->id);
  }

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> DecisionTreePredictFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *predict = as_decision_tree_predict(node);
  if (!predict) {
    return {};
  }

  const decision_tree_data_t data = get_decision_tree_data(ctx, predict);

  if (!ctx.check_ds_impl(data.obj, DSImpl::Tofino_DecisionTreeTables)) {
    return {};
  }

  const DecisionTreeTables *tables = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_single_ds<DecisionTreeTables>(data.obj);

  return std::make_unique<DecisionTreePredict>(node, tables->id, data.obj, data.features, data.prediction,
                                               ctx.get_target_ctx<TofinoContext>()->find_compute_action(load_op_id(node)));
}

} // namespace Tofino
} // namespace LibSynapse
