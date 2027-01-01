#include <LibSynapse/Modules/Tofino/Recirculate.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>

namespace LibSynapse {
namespace Tofino {

std::optional<spec_impl_t> RecirculateFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  // No reason to speculatively predict recirculations.
  return {};
}

std::vector<impl_t> RecirculateFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const EPLeaf active_leaf = ep->get_active_leaf();

  if (!active_leaf.node) {
    // Why would we recirculate if no decision was made yet?
    return decline("no active leaf");
  }

  if (active_leaf.node->forwarding_decision_already_made()) {
    // We can't recirculate if a forwarding decision was already made.
    return decline("a forwarding decision was already made on this pass");
  }

  if (active_leaf.node->get_module()->get_type() == ModuleType::Tofino_Recirculate) {
    // Don't recirculate twice in a row.
    return decline("the previous module already recirculates");
  }

  const Symbols symbols = get_relevant_dataplane_state(ep, node);

  // The build of the recirculation header is a statement of the apply block: a table
  // (place_statements).
  const std::vector<klee::ref<klee::Expr>> carried = get_values_copied_into_recirculation_header(ep, node);
  std::string why;
  std::optional<compute_step_t> step = implement_compute_step(
      ep, node,
      [&](ComputeStepBuilder &builder) {
        return place_statements(builder, ep, node, "recirculate_" + std::to_string(node->get_id()), carried, nullptr);
      },
      &why, 0);
  if (!step) {
    return decline(why.empty() ? "no stage for the recirculation header" : why);
  }
  std::unique_ptr<EP> new_ep = std::move(step->ep);
  if (!get_mutable_tofino_ctx(new_ep.get())->place_forwarding_table_after({step->action_id})) {
    return decline("no stage for the forwarding table after the decision");
  }

  const hit_rate_t hr = new_ep->get_ctx().get_profiler().get_hr(ep->get_active_leaf().node);
  new_ep->get_mutable_ctx().get_mutable_perf_oracle().add_recirculated_traffic(ep->get_node_egress(hr, ep->get_active_leaf().node));

  // The packet comes back through the ingress, so what it computes on the next lap is placed there.
  new_ep->get_mutable_ctx().get_mutable_target_ctx<TofinoContext>()->get_mutable_tna().pipeline.back_to_ingress();
  const u32 code_path = node->get_id();

  Module *module  = new Recirculate(node, symbols, code_path);
  EPNode *ep_node = new EPNode(module);

  // Note that we don't point to the next BDD node, as it was not actually implemented.
  const EPLeaf leaf(ep_node, node);
  new_ep->process_leaf(ep_node, {leaf}, EP::BDDNodeMarking::Unprocessed);

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));

  return impls;
}

std::unique_ptr<Module> RecirculateFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  // We don't actually create a module for recirculation.
  return {};
}

} // namespace Tofino
} // namespace LibSynapse