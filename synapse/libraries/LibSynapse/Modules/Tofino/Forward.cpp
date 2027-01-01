#include <LibSynapse/Modules/Tofino/Forward.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibCore/Expr.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Route;
using LibBDD::RouteOp;

std::optional<spec_impl_t> ForwardFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (node->get_type() != BDDNodeType::Route) {
    return {};
  }

  const Route *route_node = dynamic_cast<const Route *>(node);
  const RouteOp op        = route_node->get_operation();

  if (op != RouteOp::Forward) {
    return {};
  }

  // The forwarding statement's table is charged when the forward is placed (process_node), not in
  // the lookahead: charging every speculated forward copies the pipeline along each lookahead
  // path, which dominates the search's time without changing the plan it picks.
  std::optional<spec_impl_t> spec(std::in_place, decide(ep, node), speculations.ctx);
  Context &new_ctx = spec->ctx;

  const hit_rate_t node_hr                          = new_ctx.get_profiler().get_hr(node);
  const port_ingress_t node_egress                  = ep->get_speculative_node_egress(node_hr, node, speculations);
  const fwd_stats_t fwd_stats                       = new_ctx.get_profiler().get_fwd_stats(node);
  const std::unordered_set<u16> candidate_fwd_ports = new_ctx.get_profiler().get_candidate_fwd_ports(node);
  assert(fwd_stats.operation == RouteOp::Forward);
  for (const u16 device : candidate_fwd_ports) {
    const hit_rate_t dev_hr = fwd_stats.ports.at(device);
    if (dev_hr == 0_hr) {
      continue;
    }

    const double scale_factor = dev_hr / node_hr;

    port_ingress_t dev_egress = node_egress;
    dev_egress.scale(scale_factor);

    new_ctx.get_mutable_perf_oracle().add_fwd_traffic(device, dev_egress);
  }

  return spec;
}

std::vector<impl_t> ForwardFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  if (node->get_type() != BDDNodeType::Route) {
    return {};
  }

  const Route *route_node = dynamic_cast<const Route *>(node);
  const RouteOp op        = route_node->get_operation();

  if (op != RouteOp::Forward) {
    return {};
  }

  klee::ref<klee::Expr> dst_device = route_node->get_dst_device();

  // The forwarding decision is a statement of the apply block: a table (place_statements).
  std::string why;
  std::optional<compute_step_t> step = implement_compute_step(
      ep, node,
      [&](ComputeStepBuilder &builder) {
        return place_statements(builder, ep, node, "forward_" + std::to_string(node->get_id()), {dst_device}, nullptr);
      },
      &why, 0);
  if (!step) {
    return decline(why.empty() ? "no stage for the forwarding decision" : why);
  }
  std::unique_ptr<EP> new_ep = std::move(step->ep);
  if (!get_mutable_tofino_ctx(new_ep.get())->place_forwarding_table_after({step->action_id})) {
    return decline("no stage for the forwarding table after the decision");
  }

  Module *module   = new Forward(node, dst_device);
  EPNode *fwd_node = new EPNode(module);

  const EPLeaf leaf(fwd_node, node->get_next());
  new_ep->process_leaf(fwd_node, {leaf});

  const fwd_stats_t fwd_stats                       = new_ep->get_ctx().get_profiler().get_fwd_stats(node);
  const std::unordered_set<u16> candidate_fwd_ports = new_ep->get_ctx().get_profiler().get_candidate_fwd_ports(node);
  assert(fwd_stats.operation == RouteOp::Forward);
  for (const u16 device : candidate_fwd_ports) {
    const hit_rate_t dev_hr = fwd_stats.ports.at(device);
    if (dev_hr == 0_hr) {
      continue;
    }

    const port_ingress_t fwd_node_egress = new_ep->get_node_egress(dev_hr, fwd_node);
    new_ep->get_mutable_ctx().get_mutable_perf_oracle().add_fwd_traffic(device, fwd_node_egress);
  }

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> ForwardFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  if (node->get_type() != BDDNodeType::Route) {
    return {};
  }

  const Route *route_node = dynamic_cast<const Route *>(node);
  const RouteOp op        = route_node->get_operation();

  if (op != RouteOp::Forward) {
    return {};
  }

  klee::ref<klee::Expr> dst_device = route_node->get_dst_device();

  return std::make_unique<Forward>(node, dst_device);
}

} // namespace Tofino
} // namespace LibSynapse