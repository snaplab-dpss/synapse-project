#include <LibSynapse/Modules/Tofino/MinMax.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

namespace {

// A min/max call this module computes: one that is not part of a register action, on values
// the data plane can read here.
const Call *as_min_max(const TNA &tna, const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const Call *call_node = dynamic_cast<const Call *>(node);
  const call_t &call    = call_node->get_call();
  if (call.function_name != "min" && call.function_name != "max") {
    return nullptr;
  }
  if (TofinoModuleFactory::is_absorbed_by_register_modification(tna, node)) {
    return nullptr;
  }
  if (node->reads_borrowed_value_still_to_be_written(call.args.at("a").expr) ||
      node->reads_borrowed_value_still_to_be_written(call.args.at("b").expr)) {
    return nullptr;
  }
  return call_node;
}

std::unique_ptr<MinMax> build(const Call *call_node, const std::vector<DS_ID> &actions) {
  const call_t &call = call_node->get_call();
  return std::make_unique<MinMax>(call_node, call.function_name == "min", call.args.at("a").expr, call.args.at("b").expr, call.ret, actions);
}

// The ids of the ops the call takes, in the order they run: each is an action of its own.
std::vector<std::string> op_ids(const Call *call_node) {
  const call_t &call            = call_node->get_call();
  const klee::ref<klee::Expr> a = call.args.at("a").expr;
  const klee::ref<klee::Expr> b = call.args.at("b").expr;
  const bool narrowed           = MinMax::comparison_bits(a, b, call.ret) < call.ret->getWidth();
  const auto reads_packet       = [](klee::ref<klee::Expr> value) { return symbol_t::get_symbols_names(value).contains("packet_chunks"); };
  const std::string base        = call.function_name + "_" + std::to_string(call_node->get_id());

  std::vector<std::string> ids;
  if (narrowed || reads_packet(a) || reads_packet(b)) {
    ids.push_back(base + "_load");
  }
  ids.push_back(base + "_compute");
  if (narrowed) {
    ids.push_back(base + "_widen");
  }
  return ids;
}

// Places the ops one after the other; `actions` gets the action of each.
std::optional<DS_ID> place_ops(TofinoModuleFactory::ComputeStepBuilder &builder, const EP *ep, const Call *call_node,
                               const speculations_t *speculations, std::vector<DS_ID> &actions) {
  const call_t &call = call_node->get_call();

  std::unordered_set<DS_ID> deps = TofinoContext::get_control_deps(ep, call_node, speculations);
  for (const char *arg : {"a", "b"}) {
    const std::unordered_set<DS_ID> dataflow = speculations ? TofinoContext::get_dataflow_deps(ep, call_node, call.args.at(arg).expr, *speculations)
                                                            : TofinoContext::get_dataflow_deps(ep, call_node, call.args.at(arg).expr);
    deps.insert(dataflow.begin(), dataflow.end());
  }

  actions.clear();
  const std::vector<std::string> ids = op_ids(call_node);
  for (size_t i = 0; i < ids.size(); i++) {
    const bool last                   = i + 1 == ids.size();
    const std::optional<DS_ID> action = builder.place({.id      = ids[i],
                                                       .kind    = ComputeOpKind::ALU,
                                                       .width   = call.ret->getWidth(),
                                                       .fn      = "", // never shared with another path's
                                                       .args    = {call.args.at("a").expr, call.args.at("b").expr},
                                                       .out     = last ? call.ret : nullptr,
                                                       .in_hash = false},
                                                      deps);
    if (!action) {
      return {};
    }
    actions.push_back(*action);
    deps = {*action};
  }
  return actions.back();
}

} // namespace

bits_t MinMax::comparison_bits(klee::ref<klee::Expr> a, klee::ref<klee::Expr> b, klee::ref<klee::Expr> out) {
  const bits_t value_bits = std::max(LibCore::max_value_bits(a), LibCore::max_value_bits(b));
  return value_bits <= 8 ? 8 : value_bits <= 16 ? 16 : out->getWidth();
}

std::optional<spec_impl_t> MinMaxFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  const Call *call_node = as_min_max(get_tna(ep), node);
  if (!call_node) {
    return {};
  }

  std::vector<DS_ID> actions;
  std::optional<spec_impl_t> spec = speculate_compute_step(
      ep, node, [&](ComputeStepBuilder &builder) { return place_ops(builder, ep, call_node, &speculations, actions); }, speculations);
  if (spec) {
    // Not a step of a run of arithmetic: nothing is appended to these actions.
    spec->compute_step = false;
    spec->compute_actions.clear();
  }
  return spec;
}

std::vector<impl_t> MinMaxFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const Call *call_node = as_min_max(get_tna(ep), node);
  if (!call_node) {
    return {};
  }

  std::vector<DS_ID> actions;
  std::string why;
  std::optional<compute_step_t> step = implement_compute_step(
      ep, node, [&](ComputeStepBuilder &builder) { return place_ops(builder, ep, call_node, nullptr, actions); }, &why);
  if (!step) {
    return decline(why.empty() ? "no stage for the comparison" : why);
  }

  EPNode *ep_node = new EPNode(build(call_node, actions).release());

  std::unique_ptr<EP> new_ep = std::move(step->ep);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> MinMaxFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const Call *call_node = as_min_max(ctx.get_target_ctx<TofinoContext>()->get_tna(), node);
  if (!call_node) {
    return {};
  }

  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  std::vector<DS_ID> actions;
  for (const std::string &op_id : op_ids(call_node)) {
    actions.push_back(tofino_ctx->find_compute_action(op_id));
  }
  return build(call_node, actions);
}

} // namespace Tofino
} // namespace LibSynapse
