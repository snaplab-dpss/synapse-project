#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Walk.h>
#include <LibSynapse/GlobalStats.h>
#include <LibSynapse/Modules/Tofino/ArithmeticOp.h>
#include <LibSynapse/Modules/Tofino/RotateLeft.h>
#include <LibSynapse/Modules/Tofino/RotateLeftShifts.h>
#include <LibSynapse/Modules/Tofino/SendToController.h>
#include <LibBDD/Unroll.h>
#include <LibCore/Expr.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/Modules/Tofino/DataStructures/Table.h>
#include <LibSynapse/Modules/Tofino/DataStructures/ComputeAction.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/ExecutionPlan.h>

#include <unordered_set>
#include <functional>
#include <regex>
#include <klee/Expr/ExprVisitor.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Route;
using LibBDD::RouteOp;

namespace {
class ActionExprCompatibilityChecker : public klee::ExprVisitor::ExprVisitor {
private:
  std::unordered_set<std::string> symbols;
  int operations;
  bool compatible;
  size_t max_symbols;
  int max_operations;

public:
  ActionExprCompatibilityChecker(size_t _max_symbols = 1, int _max_operations = 1)
      : operations(0), compatible(true), max_symbols(_max_symbols), max_operations(_max_operations) {}

  bool is_compatible() const { return compatible; }

  Action visit_incompatible_op() {
    compatible = false;
    return Action::skipChildren();
  }

  Action visit_compatible_op() {
    operations++;
    if (operations > max_operations) {
      compatible = false;
      return Action::skipChildren();
    }
    return Action::doChildren();
  }

  Action visitRead(const klee::ReadExpr &e) override final {
    const std::string name = e.updates.root->name;
    symbols.insert(name);
    if (symbols.size() > max_symbols) {
      compatible = false;
      return Action::skipChildren();
    }
    return Action::doChildren();
  }

  Action visitConcat(const klee::ConcatExpr &e) override final { return Action::doChildren(); }

  Action visitSelect(const klee::SelectExpr &e) override final { return visit_compatible_op(); }
  Action visitExtract(const klee::ExtractExpr &e) override final { return visit_compatible_op(); }
  Action visitZExt(const klee::ZExtExpr &e) override final { return visit_compatible_op(); }
  Action visitSExt(const klee::SExtExpr &e) override final { return visit_compatible_op(); }
  Action visitAdd(const klee::AddExpr &e) override final { return visit_compatible_op(); }
  Action visitSub(const klee::SubExpr &e) override final { return visit_compatible_op(); }
  Action visitNot(const klee::NotExpr &e) override final { return visit_compatible_op(); }
  Action visitAnd(const klee::AndExpr &e) override final { return visit_compatible_op(); }
  Action visitOr(const klee::OrExpr &e) override final { return visit_compatible_op(); }
  Action visitXor(const klee::XorExpr &e) override final { return visit_compatible_op(); }
  Action visitShl(const klee::ShlExpr &e) override final { return visit_compatible_op(); }
  Action visitLShr(const klee::LShrExpr &e) override final { return visit_compatible_op(); }
  Action visitAShr(const klee::AShrExpr &e) override final { return visit_compatible_op(); }
  Action visitEq(const klee::EqExpr &e) override final { return visit_compatible_op(); }
  Action visitNe(const klee::NeExpr &e) override final { return visit_compatible_op(); }
  Action visitUlt(const klee::UltExpr &e) override final { return visit_compatible_op(); }
  Action visitUle(const klee::UleExpr &e) override final { return visit_compatible_op(); }
  Action visitUgt(const klee::UgtExpr &e) override final { return visit_compatible_op(); }
  Action visitUge(const klee::UgeExpr &e) override final { return visit_compatible_op(); }
  Action visitSlt(const klee::SltExpr &e) override final { return visit_compatible_op(); }
  Action visitSle(const klee::SleExpr &e) override final { return visit_compatible_op(); }
  Action visitSgt(const klee::SgtExpr &e) override final { return visit_compatible_op(); }
  Action visitSge(const klee::SgeExpr &e) override final { return visit_compatible_op(); }

  Action visitMul(const klee::MulExpr &e) override final { return visit_incompatible_op(); }
  Action visitUDiv(const klee::UDivExpr &e) override final { return visit_incompatible_op(); }
  Action visitSDiv(const klee::SDivExpr &e) override final { return visit_incompatible_op(); }
  Action visitURem(const klee::URemExpr &e) override final { return visit_incompatible_op(); }
  Action visitSRem(const klee::SRemExpr &e) override final { return visit_incompatible_op(); }
};

} // namespace

namespace {
// Whether the pass this node belongs to has already crossed into the egress. Read off state that
// already exists -- the plan's own nodes, and the module type each speculation records -- so the
// generic structures need nothing Tofino-specific added to them.
bool crossed_this_pass(const EP *ep, const BDDNode *node, const speculations_t &speculations) {
  // The two walks cover different stretches of time and have to be consulted in that order. The
  // speculated steps come after the plan's own nodes, so they are asked first: a recirculation the
  // lookahead predicts ends the pass exactly as a placed one does, and the pass after it is
  // entitled to its own crossing. Asking the plan first says "already crossed" for the whole
  // speculation once the plan contains one crossing, which denies every later pass a free egress
  // and made the lookahead predict five recirculations where it should have predicted one.
  for (const BDDNode *n = node; n; n = n->get_prev()) {
    auto found = std::find_if(speculations.speculations_per_node.begin(), speculations.speculations_per_node.end(),
                              [n](const spec_impl_lite_t &spec) { return spec.decision.node == n->get_id(); });
    if (found == speculations.speculations_per_node.end()) {
      continue;
    }
    if (found->recirculated) {
      return false;
    }
    if (found->fresh_context) {
      return true;
    }
  }

  // The plan's nodes on this node's own path: the lookahead visits nodes of several paths, and a
  // crossing on the active leaf's path says nothing about another branch's pass.
  for (const EPNode *prev = ep->get_leaf_ep_node_from_bdd_node(node); prev; prev = prev->get_prev()) {
    const Module *module = prev->get_module();
    if (!module || module->get_target() != TargetType::Tofino) {
      break;
    }
    if (module->get_type() == ModuleType::Tofino_SendToEgress) {
      return true;
    }
    if (module->get_type() == ModuleType::Tofino_Recirculate) {
      return false;
    }
  }

  return false;
}
} // namespace

bool TofinoModuleFactory::was_ds_already_used(const EPNode *node, DS_ID ds_id) {
  while (node) {
    if (node->get_module()->get_target() == TargetType::Tofino) {
      const TofinoModule *tofino_module = dynamic_cast<const TofinoModule *>(node->get_module());

      if (tofino_module->get_type() == ModuleType::Tofino_Recirculate || tofino_module->get_type() == ModuleType::Tofino_SendToEgress) {
        break;
      }

      if (tofino_module->get_generated_ds().contains(ds_id)) {
        // This DS was already generated in an ancestor node targeting Tofino.
        return true;
      }
    }

    node = node->get_prev();
  }

  return false;
}

bool TofinoModuleFactory::was_ds_already_used(const EPNode *leaf, const speculations_t &speculations, const BDDNode *node, addr_t obj, DSImpl ds_impl,
                                              DS_ID ds_id) {
  const BDDNode *root = nullptr;
  if (leaf && leaf->get_module()) {
    root = leaf->get_module()->get_node();
  }

  const std::map<std::pair<bdd_node_id_t, addr_t>, DSImpl> &ds_impls_decisions_per_bdd_node_and_obj =
      speculations.ctx.get_ds_impls_decisions_per_bdd_node_and_obj();

  // The speculated steps first, from this node up: they come after the plan's own nodes. A step
  // speculated with a recirculation began a new pass, and what was used before it is free again.
  const BDDNode *asked = node;
  while (node && node != root) {
    auto found_it = ds_impls_decisions_per_bdd_node_and_obj.find({node->get_id(), obj});
    if (found_it != ds_impls_decisions_per_bdd_node_and_obj.end()) {
      if (found_it->second == ds_impl) {
        return true;
      }
    }

    if (node != asked) {
      const speculations_t::node_info_t *info = speculations.find_node_info(node->get_id());
      if (info && info->recirculated) {
        return false;
      }
    }

    node = node->get_prev();
  }

  return was_ds_already_used(leaf, ds_id);
}

TofinoContext *TofinoModuleFactory::get_mutable_tofino_ctx(EP *ep) {
  Context &ctx = ep->get_mutable_ctx();
  return ctx.get_mutable_target_ctx<TofinoContext>();
}

const TofinoContext *TofinoModuleFactory::get_tofino_ctx(const EP *ep) {
  const Context &ctx = ep->get_ctx();
  return ctx.get_target_ctx<TofinoContext>();
}

TNA &TofinoModuleFactory::get_mutable_tna(EP *ep) {
  TofinoContext *ctx = get_mutable_tofino_ctx(ep);
  return ctx->get_mutable_tna();
}

bool TofinoModuleFactory::fits_register_action_outputs(const Context &ctx, int outputs) {
  return outputs <= ctx.get_target_ctx<TofinoContext>()->get_tna().tna_config.properties.max_register_action_outputs;
}

const TNA &TofinoModuleFactory::get_tna(const EP *ep) {
  const TofinoContext *ctx = get_tofino_ctx(ep);
  return ctx->get_tna();
}

bool TofinoModuleFactory::expr_fits_in_action(klee::ref<klee::Expr> expr) {
  ActionExprCompatibilityChecker checker;
  checker.visit(expr);
  return checker.is_compatible();
}

bool TofinoModuleFactory::expr_fits_in_action(klee::ref<klee::Expr> expr, size_t max_symbols) {
  ActionExprCompatibilityChecker checker(max_symbols);
  checker.visit(expr);
  return checker.is_compatible();
}

bool TofinoModuleFactory::expr_is_materializable(klee::ref<klee::Expr> expr) {
  // Can this be computed into a metadata field by an ordinary MAU action? Allows
  // a couple of inputs and a short chain of casts/slices/arithmetic (no mul/div).
  ActionExprCompatibilityChecker checker(/*max_symbols=*/2, /*max_operations=*/8);
  checker.visit(expr);
  return checker.is_compatible();
}

bool TofinoModuleFactory::is_run_transparent(ModuleType type) {
  return type == ModuleType::Tofino_Ignore || type == ModuleType::Tofino_ChecksumUpdate;
}

bool TofinoModuleFactory::is_compute_module(const Module *module) {
  return module->get_target() == TargetType::Tofino &&
         (module->get_type() == ModuleType::Tofino_ArithmeticOp || module->get_type() == ModuleType::Tofino_RotateLeft ||
          module->get_type() == ModuleType::Tofino_RotateLeftShifts);
}

namespace {

void push_unique(std::vector<DS_ID> &actions, const DS_ID &id) {
  if (std::find(actions.begin(), actions.end(), id) == actions.end()) {
    actions.push_back(id);
  }
}

// Ignored nodes do nothing in the data plane: a reordering may interleave them with the steps
// of a run without breaking it.
void collect_ep_compute_run_from(const EPNode *ep_node, std::vector<DS_ID> &actions) {
  while (
      ep_node && ep_node->get_module() &&
      (TofinoModuleFactory::is_compute_module(ep_node->get_module()) || TofinoModuleFactory::is_run_transparent(ep_node->get_module()->get_type()))) {
    if (TofinoModuleFactory::is_compute_module(ep_node->get_module())) {
      const TofinoModule *module = dynamic_cast<const TofinoModule *>(ep_node->get_module());
      for (const DS_ID &id : module->get_generated_ds()) {
        push_unique(actions, id);
      }
    }
    ep_node = ep_node->get_prev();
  }
}

void collect_ep_compute_run(const EP *ep, std::vector<DS_ID> &actions) {
  if (!ep->has_active_leaf()) {
    return;
  }
  collect_ep_compute_run_from(ep->get_active_leaf().node, actions);
}

} // namespace

namespace {
// The name of the symbol `symbol` reads, for ids.
std::string to_string(klee::ref<klee::Expr> symbol) {
  std::string name;
  assert_or_panic(LibCore::is_readLSB(symbol, name), "Not a symbol read");
  return name;
}
} // namespace

// The compute actions on the plan's path to `ep`'s active leaf, every pass, plus the ones a
// speculation placed so far: what an op on this path may not share by shape.
std::unordered_set<DS_ID> path_compute_actions(const EP *ep, const speculations_t *speculations) {
  std::unordered_set<DS_ID> actions;
  // This pass only. Two values of one pass cannot share a field, because both are live at once,
  // which is what this set is for. A lap before this one is a different matter: the packet came
  // back round, and what it computed then is gone unless it travels in the state header, so the
  // same action can run again on this lap's values.
  for (const EPNode *ep_node = ep->has_active_leaf() ? ep->get_active_leaf().node : nullptr; ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    if (module && module->get_type() == ModuleType::Tofino_Recirculate) {
      break;
    }
    if (module && TofinoModuleFactory::is_compute_module(module)) {
      for (const DS_ID &id : dynamic_cast<const TofinoModule *>(module)->get_generated_ds()) {
        actions.insert(id);
      }
    }
  }
  if (speculations) {
    for (const spec_impl_lite_t &spec : speculations->speculations_per_node) {
      if (const speculations_t::node_info_t *info = speculations->find_node_info(spec.decision.node)) {
        actions.insert(info->actions.begin(), info->actions.end());
      }
    }
  }
  return actions;
}

namespace {

// The compute nodes' data flow, computed once: node ids are stable across the BDD reorderings the
// search tries, and the flow between op nodes is the program's, not the order's.
struct chain_map_t {
  bool computed = false;
  std::unordered_set<std::string> produced;                // Symbols the slotted nodes produce.
  std::unordered_set<LibBDD::bdd_node_id_t> slotted_nodes; // The core (rotates and what feeds them), plus what follows it short of an xor.
  std::unordered_set<LibBDD::bdd_node_id_t> exit_nodes;    // The xors after the core: hash-unit ops into metadata.
};

chain_map_t &chain_map(const BDD *bdd) {
  static std::unordered_map<const LibCore::SymbolManager *, chain_map_t> map_of_program;
  chain_map_t &map = map_of_program[bdd->get_symbol_manager()];
  if (map.computed) {
    return map;
  }
  map.computed = true;
  struct node_info_t {
    LibBDD::bdd_node_id_t id;
    bool rotate;
    bool xor_op;
    std::string out;
    std::unordered_set<std::string> reads;
  };
  std::vector<node_info_t> nodes;
  bdd->get_root()->visit_nodes([&](const BDDNode *node) {
    if (!LibBDD::is_compute_call(node)) {
      return BDDNodeVisitAction::Continue;
    }
    const LibBDD::call_t &call = dynamic_cast<const LibBDD::Call *>(node)->get_call();
    node_info_t info{node->get_id(), call.function_name == "rotate_left", call.function_name == "op_xor", "", {}};
    LibCore::is_readLSB(call.ret, info.out);
    for (const symbol_t &symbol : node->get_used_symbols().get()) {
      info.reads.insert(symbol.name);
    }
    nodes.push_back(info);
    return BDDNodeVisitAction::Continue;
  });
  std::unordered_map<std::string, size_t> producer; // Symbol -> the node producing it.
  std::unordered_map<std::string, std::vector<size_t>> readers;
  for (size_t i = 0; i < nodes.size(); i++) {
    if (!nodes[i].out.empty()) {
      producer[nodes[i].out] = i;
    }
    for (const std::string &read : nodes[i].reads) {
      readers[read].push_back(i);
    }
  }
  // The core: the rotates and, backwards through what they read, everything that feeds one.
  std::vector<bool> core(nodes.size(), false);
  std::vector<size_t> worklist;
  for (size_t i = 0; i < nodes.size(); i++) {
    if (nodes[i].rotate) {
      core[i] = true;
      worklist.push_back(i);
    }
  }
  while (!worklist.empty()) {
    const size_t i = worklist.back();
    worklist.pop_back();
    for (const std::string &read : nodes[i].reads) {
      auto producer_it = producer.find(read);
      if (producer_it != producer.end() && !core[producer_it->second]) {
        core[producer_it->second] = true;
        worklist.push_back(producer_it->second);
      }
    }
  }
  // After the chain: forwards from the core's values through their readers.
  std::vector<bool> post(nodes.size(), false);
  for (size_t i = 0; i < nodes.size(); i++) {
    if (core[i]) {
      worklist.push_back(i);
    }
  }
  while (!worklist.empty()) {
    const size_t i = worklist.back();
    worklist.pop_back();
    if (nodes[i].out.empty()) {
      continue;
    }
    for (size_t reader : readers[nodes[i].out]) {
      if (!core[reader] && !post[reader]) {
        post[reader] = true;
        worklist.push_back(reader);
      }
    }
  }
  // After the core, an xor leaves the chain through the hash unit; anything else -- an add of
  // two state words -- can only run on the ALU, so it stays in slots with the core.
  for (size_t i = 0; i < nodes.size(); i++) {
    if (core[i] || (post[i] && !nodes[i].xor_op)) {
      map.slotted_nodes.insert(nodes[i].id);
      if (!nodes[i].out.empty()) {
        map.produced.insert(nodes[i].out);
      }
    } else if (post[i]) {
      map.exit_nodes.insert(nodes[i].id);
    }
  }
  if (Walk::enabled()) {
    std::cerr << "[chain-map] " << nodes.size() << " compute nodes: " << map.slotted_nodes.size() << " in slots (core and what follows it), "
              << map.exit_nodes.size() << " xors leaving through the hash unit; the rest:";
    for (const node_info_t &info : nodes) {
      if (!core[&info - &nodes[0]] && !post[&info - &nodes[0]]) {
        std::cerr << " " << info.id;
      }
    }
    std::cerr << "\n";
  }
  return map;
}

} // namespace

bool TofinoModuleFactory::is_past_egress_crossing(const EP *ep, const BDDNode *node, const speculations_t &speculations) {
  return crossed_this_pass(ep, node, speculations);
}

std::unordered_set<DS_ID> TofinoModuleFactory::get_crossing_deps(const EP *ep, const BDDNode *node) {
  const std::unordered_set<std::string> &in_state_headers = chain_map(ep->get_bdd()).produced;
  std::unordered_set<DS_ID> deps                          = TofinoContext::get_control_deps(ep, node);
  for (const symbol_t &symbol : get_relevant_dataplane_state(ep, node).get()) {
    if (symbol.name == "packet_chunks" || symbol.name == "next_time" || symbol.name == "DEVICE" || in_state_headers.contains(symbol.name)) {
      continue;
    }
    const std::unordered_set<DS_ID> producers = TofinoContext::get_dataflow_deps(ep, node, symbol.expr);
    deps.insert(producers.begin(), producers.end());
  }
  return deps;
}

bool TofinoModuleFactory::is_hash_chain_node(const BDD *bdd, const BDDNode *node) { return chain_map(bdd).slotted_nodes.contains(node->get_id()); }

bool TofinoModuleFactory::is_hash_chain_post(const BDD *bdd, const BDDNode *node) { return chain_map(bdd).exit_nodes.contains(node->get_id()); }

bool TofinoModuleFactory::reads_outside(const BDD *bdd, klee::ref<klee::Expr> expr) {
  const chain_map_t &map = chain_map(bdd);
  for (const std::string &name : symbol_t::get_symbols_names(expr)) {
    if (!map.produced.contains(name)) {
      return true; // A packet field (packet_chunks), another call's return value, or an op's off the core.
    }
  }
  return false;
}

std::vector<TofinoModuleFactory::compute_operand_t>
TofinoModuleFactory::get_operands_to_compute(const std::string &op_id_base, const std::vector<std::pair<std::string, klee::ref<klee::Expr>>> &exprs,
                                             const BDD *bdd, OutsideOperands mode) {
  std::vector<compute_operand_t> operands;
  for (const auto &[suffix, expr] : exprs) {
    const bool plain   = LibCore::is_plain_value(expr);
    const bool outside = mode != OutsideOperands::Keep && !LibCore::is_constant(expr) && reads_outside(bdd, expr);
    if (outside && mode == OutsideOperands::Inline) {
      continue;
    }
    if (plain && !(outside && mode == OutsideOperands::Load)) {
      continue;
    }
    bool via_hash = false;
    if (outside && expr->getWidth() <= Tofino::ComputeAction::MAX_HASH_BITS_PER_ACTION) {
      // Read from outside by the hash unit: a plain value or a layout of one (a load), or an
      // xor of chain values with it. Anything else the hash unit cannot compute stays an ALU
      // op, and its outside operand joins the cluster.
      bool only_outside = true;
      for (const std::string &name : symbol_t::get_symbols_names(expr)) {
        only_outside &= !chain_map(bdd).produced.contains(name);
      }
      via_hash = only_outside || expr->getKind() == klee::Expr::Xor;
    }
    operands.push_back({expr, op_id_base + suffix, "", via_hash});
  }
  return operands;
}

bool TofinoModuleFactory::place_operand_ops(ComputeStepBuilder &builder, const EP *ep, const BDDNode *node, std::vector<compute_operand_t> &operands,
                                            const speculations_t *speculations) {
  for (compute_operand_t &operand : operands) {
    std::unordered_set<DS_ID> deps          = speculations ? TofinoContext::get_dataflow_deps(ep, node, operand.expr, *speculations)
                                                           : TofinoContext::get_dataflow_deps(ep, node, operand.expr);
    const std::unordered_set<DS_ID> control = TofinoContext::get_control_deps(ep, node, speculations);
    deps.insert(control.begin(), control.end());
    // Keyed like the op node of the same expression (op_xor for a xor, ...): the BDD unrolls a
    // rotate's argument and that expression's own op node separately, and the two are one
    // placement on a path holding both.
    const std::optional<DS_ID> action = builder.place({.id      = operand.op_id,
                                                       .kind    = operand.via_hash ? ComputeOpKind::Hash : ComputeOpKind::ALU,
                                                       .width   = operand.expr->getWidth(),
                                                       .fn      = LibBDD::unrolled_op_name(operand.expr).value_or("operand"),
                                                       .args    = {operand.expr},
                                                       .out     = nullptr,
                                                       .in_hash = operand.via_hash},
                                                      deps);
    if (!action) {
      return false;
    }
    operand.action_id = *action;
  }
  return true;
}

std::unordered_set<DS_ID> TofinoModuleFactory::get_op_deps(const EP *ep, const BDDNode *node, const std::vector<klee::ref<klee::Expr>> &plain,
                                                           const std::vector<compute_operand_t> &computed, const speculations_t *speculations) {
  std::unordered_set<DS_ID> deps;
  for (const klee::ref<klee::Expr> &expr : plain) {
    const std::unordered_set<DS_ID> d =
        speculations ? TofinoContext::get_dataflow_deps(ep, node, expr, *speculations) : TofinoContext::get_dataflow_deps(ep, node, expr);
    deps.insert(d.begin(), d.end());
  }
  for (const compute_operand_t &operand : computed) {
    deps.insert(operand.action_id);
  }
  const std::unordered_set<DS_ID> control = TofinoContext::get_control_deps(ep, node, speculations);
  deps.insert(control.begin(), control.end());
  return deps;
}

std::vector<DS_ID> TofinoModuleFactory::get_compute_run_actions(const EP *ep) {
  std::vector<DS_ID> actions;
  collect_ep_compute_run(ep, actions);
  return actions;
}

std::vector<DS_ID> TofinoModuleFactory::get_compute_run_actions(const EP *ep, const BDDNode *node, const speculations_t &speculations) {
  // Up the node's own path: the pass's compute steps (nearest first), then the plan's from the
  // leaf of the node's branch, until anything that is not a compute step or transparent, or a
  // recirculation.
  std::vector<DS_ID> actions;
  for (const BDDNode *n = node->get_prev(); n; n = n->get_prev()) {
    const speculations_t::node_info_t *info = speculations.find_node_info(n->get_id());
    if (!info) {
      collect_ep_compute_run_from(ep->get_leaf_ep_node_from_bdd_node(node), actions);
      break;
    }
    if (!info->compute_step && !TofinoModuleFactory::is_run_transparent(info->module)) {
      break;
    }
    for (const DS_ID &action : info->actions) {
      push_unique(actions, action);
    }
    if (info->recirculated) {
      break;
    }
  }
  return actions;
}

namespace {

// Where an op computing a body op of an unrolled loop's iteration sits (loop_key_t).
struct loop_place_t {
  loop_key_t key;
  size_t loop;
  size_t iteration;
};

// The iteration of `loop` a node computes, the latest of those it carries (a rotate holds an op
// of its own iteration inline).
std::optional<size_t> node_iteration(const loops_t &loops, bdd_node_id_t id, size_t loop) {
  auto found_it = loops.nodes.find(id);
  if (found_it == loops.nodes.end()) {
    return {};
  }
  std::optional<size_t> iteration;
  for (const loop_node_t &entry : found_it->second) {
    if (entry.loop == loop && entry.role == LoopNodeRole::Iteration) {
      iteration = std::max(iteration.value_or(0), entry.iteration);
    }
  }
  return iteration;
}

// `op`, placed for `node` in the pass `ep`'s active leaf is in: the body op of an iteration, at
// its position among the loop's iterations this pass has placed so far.
std::optional<loop_place_t> find_loop_place(const EP *ep, const BDDNode *node, const compute_op_t &op, bool egress) {
  const loops_t &loops = ep->get_ctx().get_loops(ep->get_bdd());
  auto found_it        = loops.nodes.find(node->get_id());
  if (found_it == loops.nodes.end()) {
    return {};
  }
  std::optional<loop_node_t> own;
  const auto pick = [&](const std::vector<loop_node_t> &entries) {
    for (const loop_node_t &entry : entries) {
      if (entry.role == LoopNodeRole::Iteration && loops.loops[entry.loop].body[entry.body_op].fn == op.fn &&
          (!own || entry.iteration > own->iteration)) {
        own = entry;
      }
    }
  };
  pick(found_it->second);
  // An operation a rotate holds inline that an op node of its own also computes: that node's.
  if (!own && op.args.size() == 1) {
    if (const auto value_it = loops.values.find(LibCore::expr_to_string(op.args[0], true)); value_it != loops.values.end()) {
      if (const auto entries_it = loops.nodes.find(value_it->second); entries_it != loops.nodes.end()) {
        pick(entries_it->second);
      }
    }
  }
  if (!own) {
    return {};
  }
  // The pass reaches back no further than the node's own iteration: an op of an earlier iteration a
  // rotate holds inline is that iteration's value, computed with that iteration, not at this pass's key.
  size_t first = node_iteration(loops, node->get_id(), own->loop).value_or(own->iteration);
  for (const EPNode *ep_node = ep->get_leaf_ep_node_from_bdd_node(node); ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    if (!module) {
      continue;
    }
    if (module->get_type() == ModuleType::Tofino_Recirculate || module->get_type() == ModuleType::Tofino_SendToEgress) {
      break;
    }
    if (!module->get_node()) {
      continue;
    }
    if (const std::optional<size_t> iteration = node_iteration(loops, module->get_node()->get_id(), own->loop)) {
      first = std::min(first, *iteration);
    }
  }
  if (own->iteration < first) {
    return {}; // Computed in an earlier pass: the value is named there, not placed again at this pass's key.
  }
  return loop_place_t{{loops.body_of[own->loop], own->body_op, egress, own->iteration - first}, own->loop, own->iteration};
}

// A value an iteration of a loop with body `body` takes from the iteration before it: an
// iteration's state op, a step, or the prefix. With the body op it stands for, when known: a
// prefix value's only once a match lined it up with one (TofinoContext::set_loop_role).
struct loop_state_value_t {
  std::string symbol;
  std::optional<size_t> role;
};

std::optional<loop_state_value_t> loop_state_value(const loops_t &loops, const BDD *bdd, const TofinoContext *ctx, size_t body,
                                                   klee::ref<klee::Expr> expr) {
  std::string name;
  if (!LibCore::is_readLSB(expr, name)) {
    return {};
  }
  auto producer_it = loops.producers.find(name);
  if (producer_it == loops.producers.end()) {
    return {};
  }
  const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(bdd->get_node_by_id(producer_it->second));
  for (const loop_node_t &entry : loops.nodes.at(producer_it->second)) {
    if (loops.body_of[entry.loop] != body) {
      continue;
    }
    const LibBDD::loop_t &loop = loops.loops[entry.loop];
    switch (entry.role) {
    case LoopNodeRole::Iteration:
      // The node's own call, not an op it holds inline: that one has no symbol.
      if (call && loop.body[entry.body_op].fn == call->get_call().function_name) {
        return loop_state_value_t{name, entry.body_op};
      }
      break;
    case LoopNodeRole::Step:
      return loop_state_value_t{name, entry.body_op};
    case LoopNodeRole::Prefix: {
      const auto role_it = loops.roles.find(name);
      return loop_state_value_t{name, role_it != loops.roles.end() ? std::optional<size_t>(role_it->second) : ctx->get_loop_role(name)};
    }
    }
  }
  return {};
}

struct loop_share_t {
  loop_state_value_t ours;
  loop_state_value_t theirs;
  klee::ref<klee::Expr> ours_expr;
  klee::ref<klee::Expr> theirs_expr;
};

// Whether `ours`, read by an iteration op, is what `theirs` is to the op placed at its key, but
// for the values the two take from the iterations before them, which `shares` collects: those
// must stand for the same body op, where that is known. A commutative op may hold its operands
// in either order; when both orders line up and nothing tells them apart, there is no match.
bool match_loop_operand(const loops_t &loops, const BDD *bdd, const TofinoContext *ctx, size_t body, klee::ref<klee::Expr> ours,
                        klee::ref<klee::Expr> theirs, std::vector<loop_share_t> &shares) {
  if (ours == theirs) {
    return true;
  }
  // A rotate holds the op before it inline (the previous iteration's last op, a step): the value
  // is the one that op's node computes, placed already, and read by its symbol.
  const auto named = [&](klee::ref<klee::Expr> expr) -> klee::ref<klee::Expr> {
    std::string symbol;
    const std::optional<std::string> fn = LibBDD::unrolled_op_name(expr);
    if (LibCore::is_readLSB(expr, symbol) || !fn) {
      return expr;
    }
    const std::optional<compute_reuse_t> producer = ctx->find_reusable_compute_op(
        compute_op_t{.id = "", .kind = ComputeOpKind::ALU, .width = expr->getWidth(), .fn = *fn, .args = {expr}, .out = nullptr, .in_hash = false});
    return producer && !producer->op.out.isNull() ? ctx->canonical_value(producer->op.out) : expr;
  };
  if (klee::ref<klee::Expr> ours_named = named(ours), theirs_named = named(theirs); ours_named != ours || theirs_named != theirs) {
    std::vector<loop_share_t> by_name = shares;
    if (match_loop_operand(loops, bdd, ctx, body, ours_named, theirs_named, by_name)) {
      shares = std::move(by_name);
      return true;
    }
  }
  const std::optional<loop_state_value_t> a = loop_state_value(loops, bdd, ctx, body, ours);
  const std::optional<loop_state_value_t> b = loop_state_value(loops, bdd, ctx, body, theirs);
  if (a || b) {
    if (!a || !b || ours->getWidth() != theirs->getWidth() || (a->role && b->role && *a->role != *b->role)) {
      return false;
    }
    shares.push_back({*a, *b, ours, theirs});
    return true;
  }
  // A read of another symbol, or of a symbol as no loop value, is another value: the kids of a
  // read are only its index.
  if (ours->getKind() != theirs->getKind() || ours->getWidth() != theirs->getWidth() || ours->getNumKids() != theirs->getNumKids() ||
      ours->getNumKids() == 0 || ours->getKind() == klee::Expr::Read) {
    return false;
  }
  if (ours->getKind() == klee::Expr::Extract &&
      static_cast<const klee::ExtractExpr *>(ours.get())->offset != static_cast<const klee::ExtractExpr *>(theirs.get())->offset) {
    return false;
  }
  const auto match_kids = [&](bool swap, std::vector<loop_share_t> &into) {
    for (unsigned i = 0; i < ours->getNumKids(); i++) {
      if (!match_loop_operand(loops, bdd, ctx, body, ours->getKid(i), theirs->getKid(swap ? ours->getNumKids() - 1 - i : i), into)) {
        return false;
      }
    }
    return true;
  };
  std::vector<loop_share_t> in_order = shares;
  const bool straight                = match_kids(false, in_order);
  const bool commutative =
      ours->getNumKids() == 2 && (ours->getKind() == klee::Expr::Add || ours->getKind() == klee::Expr::Xor || ours->getKind() == klee::Expr::And ||
                                  ours->getKind() == klee::Expr::Or || ours->getKind() == klee::Expr::Mul);
  std::vector<loop_share_t> swapped = shares;
  const bool crossed                = commutative && match_kids(true, swapped);
  if (straight && crossed) {
    const auto unknown = [&](const std::vector<loop_share_t> &candidate) {
      size_t n = 0;
      for (size_t i = shares.size(); i < candidate.size(); i++) {
        n += (!candidate[i].ours.role || !candidate[i].theirs.role) ? 1 : 0;
      }
      return n;
    };
    const auto same = [&]() {
      if (in_order.size() != swapped.size()) {
        return false;
      }
      for (size_t i = shares.size(); i < in_order.size(); i++) {
        if (in_order[i].ours.symbol != swapped[i].ours.symbol || in_order[i].theirs.symbol != swapped[i].theirs.symbol) {
          return false;
        }
      }
      return true;
    };
    if (!same() && unknown(in_order) == unknown(swapped)) {
      return false;
    }
    shares = unknown(in_order) <= unknown(swapped) ? in_order : swapped;
    return true;
  }
  if (straight || crossed) {
    shares = straight ? in_order : swapped;
    return true;
  }
  return false;
}

} // namespace

namespace {

void collect_packet_bytes(klee::ref<klee::Expr> expr, std::unordered_set<u64> &bytes, bool &all_known) {
  if (const klee::ReadExpr *read = llvm::dyn_cast<klee::ReadExpr>(expr.get())) {
    if (read->updates.root->name == "packet_chunks") {
      if (LibCore::is_constant(read->index)) {
        bytes.insert(LibCore::solver_toolbox.value_from_expr(read->index));
      } else {
        all_known = false;
      }
    }
    return;
  }
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    collect_packet_bytes(expr->getKid(i), bytes, all_known);
  }
}

const std::unordered_set<u64> &get_computed_packet_bytes(const BDD *bdd) {
  static std::unordered_map<const LibCore::SymbolManager *, std::unordered_set<u64>> computed_of_program;
  const auto [found_it, is_new]     = computed_of_program.try_emplace(bdd->get_symbol_manager());
  std::unordered_set<u64> &computed = found_it->second;
  if (!is_new) {
    return computed;
  }
  for (const LibBDD::Call *returned : bdd->get_root()->get_future_functions({"packet_return_chunk"})) {
    const LibBDD::Call *borrowed = returned->packet_borrow_from_return();
    if (!borrowed) {
      continue;
    }
    klee::ref<klee::Expr> before = borrowed->get_call().extra_vars.at("the_chunk").second;
    klee::ref<klee::Expr> after  = returned->get_call().args.at("the_chunk").in;
    for (const LibCore::expr_mod_t &change : LibCore::build_expr_mods(before, after)) {
      bool from_computed = false;
      for (const std::string &name : symbol_t::get_symbols_names(change.expr)) {
        from_computed |= name != "packet_chunks";
      }
      if (!from_computed) {
        continue;
      }
      std::unordered_set<u64> chunk;
      bool all_known = true;
      collect_packet_bytes(before, chunk, all_known);
      if (chunk.empty()) {
        continue;
      }
      const u64 first = *std::min_element(chunk.begin(), chunk.end());
      for (bits_t bit = change.offset; bit < change.offset + change.width; bit += 8) {
        computed.insert(first + bit / 8);
      }
    }
  }
  return computed;
}

bool reads_value_no_step_produces(const TofinoContext *ctx, const BDDNode *node, const compute_op_t &op) {
  std::unordered_set<std::string> read;
  for (klee::ref<klee::Expr> arg : op.args) {
    read.merge(symbol_t::get_symbols_names(arg));
  }

  for (const BDDNode *ancestor = node->get_prev(); ancestor; ancestor = ancestor->get_prev()) {
    const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(ancestor);
    if (!call) {
      continue;
    }
    for (const symbol_t &symbol : call->get_local_symbols().get()) {
      if (symbol.name != "packet_chunks" && read.contains(symbol.name) && !ctx->get_producer(symbol.expr)) {
        return true;
      }
    }
  }
  return false;
}

bool has_recirculated_since_path_of(const EP *ep, const BDDNode *their_node) {
  if (!their_node) {
    return false;
  }

  std::unordered_set<bdd_node_id_t> their_path;
  for (const BDDNode *theirs = their_node; theirs; theirs = theirs->get_prev()) {
    their_path.insert(theirs->get_id());
  }

  for (const EPNode *ep_node = ep->get_active_leaf().node; ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    if (module && module->get_node() && their_path.contains(module->get_node()->get_id())) {
      return false;
    }
    if (module && module->get_type() == ModuleType::Tofino_Recirculate) {
      return true;
    }
  }
  return false;
}

bool runs_on_alu(const BDD *bdd, const compute_op_t &op) {
  if (op.kind != ComputeOpKind::Hash || op.fn == "rotate_left") {
    return false;
  }
  const chain_map_t &chain = chain_map(bdd);
  std::unordered_set<u64> read;
  bool all_known = true;
  for (klee::ref<klee::Expr> arg : op.args) {
    for (const std::string &name : symbol_t::get_symbols_names(arg)) {
      if (name != "packet_chunks" && !chain.produced.contains(name)) {
        return false;
      }
    }
    collect_packet_bytes(arg, read, all_known);
  }
  if (read.empty() || !all_known) {
    return false;
  }
  const std::unordered_set<u64> &rewritten = get_computed_packet_bytes(bdd);
  return std::none_of(read.begin(), read.end(), [&rewritten](u64 byte) { return rewritten.contains(byte); });
}

} // namespace

std::optional<DS_ID> TofinoModuleFactory::ComputeStepBuilder::place(const compute_op_t &requested, std::unordered_set<DS_ID> deps) {
  auto placed_it = placed_ops.find(requested.id);
  if (placed_it != placed_ops.end()) {
    return placed_it->second;
  }

  compute_op_t op = requested;
  op.on_alu |= runs_on_alu(ep->get_bdd(), op);

  if (new_pass) {
    std::erase_if(deps, [this](const DS_ID &dep) { return std::find(actions.begin(), actions.end(), dep) == actions.end(); });
  }

  // The same function of the same values, placed already: on a mutually exclusive path, reuse
  // that action, in this gress and no earlier than this op's producers, and pay nothing; on this
  // very path, the value is computed already (a rotate's operand and the op node of the same
  // expression), so the op is that computation.
  Pipeline &pipeline     = ctx->get_mutable_tna().pipeline;
  compute_op_t canonical = ctx->canonical_op(op);
  const int soonest      = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  // The compute actions of this pass so far: the run's, this builder's, and what the op waits for.
  const auto pass_actions = [&]() {
    std::unordered_set<DS_ID> pass(run.begin(), run.end());
    pass.insert(actions.begin(), actions.end());
    pass.insert(deps.begin(), deps.end());
    return pass;
  };
  // This builder's own actions and the run it extends are this path's too, and this pass's.
  std::unordered_set<DS_ID> own_actions = path_actions;
  own_actions.insert(actions.begin(), actions.end());
  own_actions.insert(run.begin(), run.end());

  // An action a node of this path created stays this path's own once another path calls it too:
  // the path still computes the value with it, and the other path only calls it.
  const auto created_on_this_path = [&](const DS_ID &action_id) {
    const ComputeAction *action = dynamic_cast<const ComputeAction *>(ctx->get_data_structures().get_ds_from_id(action_id));
    for (const BDDNode *ancestor = node; action && ancestor; ancestor = ancestor->get_prev()) {
      if (ancestor->get_id() == action->obj) {
        return true;
      }
    }
    return false;
  };

  // On this very path the value is computed already, wherever that was; from another path it
  // has to sit where this path's producers allow.
  const auto same_path_of = [&](const compute_reuse_t &original) {
    return own_actions.contains(original.action) && (!ctx->is_shared_compute_action(original.action) || created_on_this_path(original.action));
  };
  // On this very path the op names a value computed already, in whichever gress that was (a rotate
  // past a cut holding the op before the cut inline); from another path it has to sit where this
  // path's producers allow.
  // Whether this path computed the action already, in any pass: a lap before this one included,
  // since every value of the chain travels in the state header.
  const auto computed_on_this_path = [&](const DS_ID &action) {
    if (own_actions.contains(action)) {
      return true;
    }
    for (const EPNode *ep_node = (ep && ep->has_active_leaf()) ? ep->get_active_leaf().node : nullptr; ep_node; ep_node = ep_node->get_prev()) {
      const Module *module = ep_node->get_module();
      if (module && is_compute_module(module) && dynamic_cast<const TofinoModule *>(module)->get_generated_ds().contains(action)) {
        return true;
      }
    }
    return false;
  };
  // Only in this gress: an equal key is no equal value once loop iterations share fields (a later
  // iteration's op reads the same canonical symbols as an earlier one's), so a value carried from
  // the other gress is named by the BDD node computing it instead, before the registry is asked.
  const auto usable = [&](const compute_reuse_t &original) {
    const std::optional<Gress> gress = pipeline.get_placed_gress(original.action);
    const int stage                  = pipeline.get_placed_stage(original.action);
    return gress && *gress == pipeline.get_gress() && soonest >= 0 && (same_path_of(original) || stage >= soonest);
  };
  // Another path's action placed earlier than this path reaches it: the emitter hoists a shared
  // run to the join after both arms and bf-p4c lays it out after both, so move it down, and what
  // depends on it with it -- when the pipeline still fits.
  PlacementStatus move_status = PlacementStatus::Unknown;
  const auto movable          = [&](const compute_reuse_t &original) {
    const std::optional<Gress> gress = pipeline.get_placed_gress(original.action);
    if (!gress || *gress != pipeline.get_gress() || soonest < 0 || same_path_of(original)) {
      return false;
    }
    move_status = pipeline.delay(original.action, deps);
    return move_status == PlacementStatus::Success;
  };
  // Without long branches an action called from two paths is a table on each of them.
  const auto place_call = [&](const compute_reuse_t &original) {
    if (same_path_of(original) || pipeline.properties.long_branches) {
      return true;
    }
    const compute_op_t call_op{
        .id = "call_" + op.id, .kind = op.kind, .width = op.width, .fn = "", .args = {}, .out = nullptr, .in_hash = op.in_hash};
    ComputeAction *call = new ComputeAction(call_op.id, node->get_id(), {call_op});
    if (!ctx->can_place(call, deps)) {
      delete call;
      return false;
    }
    ctx->place(node->get_id(), call, deps);
    return true;
  };
  const auto operand_held_elsewhere = [&](const compute_reuse_t &original) {
    if (!ep || !ep->has_active_leaf() || same_path_of(original) || !reads_value_no_step_produces(ctx, node, canonical)) {
      return false;
    }
    const ComputeAction *action = dynamic_cast<const ComputeAction *>(ctx->get_data_structures().get_ds_from_id(original.action));
    return action && has_recirculated_since_path_of(ep, ep->get_bdd()->get_node_by_id(action->obj));
  };
  const auto take = [&](const compute_reuse_t &original) -> DS_ID {
    const bool same_path = same_path_of(original);
    ctx->reuse_compute_op(canonical, original, same_path);
    placed_ops.insert({op.id, original.action});
    (same_path ? GlobalStats::num_compute_ops_deduped : GlobalStats::num_compute_ops_reused)++;
    return original.action;
  };
  // A loop op node this path placed already computes exactly this expression (a rotate past a cut
  // holding the op before the cut inline): the BDD names the node, so the op is that node's value,
  // whatever the registry's keys have become since it was placed.
  if (ep && op.args.size() == 1) {
    const loops_t &loops = ep->get_ctx().get_loops(ep->get_bdd());
    const auto value_it  = loops.values.find(LibCore::expr_to_string(op.args[0], true));
    if (value_it != loops.values.end() && value_it->second != node->get_id()) {
      for (const EPNode *ep_node = ep->has_active_leaf() ? ep->get_active_leaf().node : nullptr; ep_node; ep_node = ep_node->get_prev()) {
        const Module *module = ep_node->get_module();
        if (!module || module->get_type() != ModuleType::Tofino_ArithmeticOp || !module->get_node() ||
            module->get_node()->get_id() != value_it->second) {
          continue;
        }
        const ArithmeticOp *producer            = dynamic_cast<const ArithmeticOp *>(module);
        std::optional<compute_reuse_t> original = ctx->get_compute_reuse(producer->get_op_id());
        if (!original) {
          const ComputeAction *action = dynamic_cast<const ComputeAction *>(ctx->get_data_structures().get_ds_from_id(producer->get_action_id()));
          for (const compute_op_t &placed : action ? action->ops : std::vector<compute_op_t>{}) {
            if (placed.id == producer->get_op_id()) {
              original = compute_reuse_t{producer->get_action_id(), placed, {}};
            }
          }
        }
        if (original) {
          if (full_placer && Walk::enabled()) {
            std::cerr << "[named] " << op.id << " is node " << value_it->second << "'s value: " << original->op.id << " in " << original->action
                      << "\n";
          }
          ctx->reuse_compute_op(canonical, *original, /*same_path=*/true);
          placed_ops.insert({op.id, original->action});
          GlobalStats::num_compute_ops_deduped++;
          return original->action;
        }
        break;
      }
      // The lookahead's own steps are in no plan node: the producing node's op is looked up by
      // the id it was placed under, in the context the lookahead placed it in. Without this the
      // lookahead recomputes every such operand from scratch, an op and a hash op per rotate that
      // the plan never has, and its passes come out fuller than the plan's.
      if (!full_placer) {
        if (const LibBDD::Call *producer_call = dynamic_cast<const LibBDD::Call *>(ep->get_bdd()->get_node_by_id(value_it->second))) {
          const std::string producer_id           = producer_call->get_call().function_name + "_" + std::to_string(value_it->second);
          std::optional<compute_reuse_t> original = ctx->get_compute_reuse(producer_id);
          for (const auto &[action_id, ds] : ctx->get_data_structures().get_data_per_id()) {
            const ComputeAction *action = original ? nullptr : dynamic_cast<const ComputeAction *>(ds);
            for (const compute_op_t &placed : action ? action->ops : std::vector<compute_op_t>{}) {
              if (placed.id == producer_id) {
                original = compute_reuse_t{action_id, placed, {}};
              }
            }
          }
          if (original) {
            ctx->reuse_compute_op(canonical, *original, /*same_path=*/true);
            placed_ops.insert({op.id, original->action});
            GlobalStats::num_compute_ops_deduped++;
            return original->action;
          }
        }
      }
    }
  }

  // An equal key is no equal value between two iterations of one loop: once they share fields, a
  // later iteration's op reads the same canonical symbols as an earlier one's. Such a match is the
  // loop's to make (below), as a call of the earlier iteration's action, never a naming of its value.
  const auto loop_iterations_of = [&](const std::string &op_id) {
    std::set<std::pair<size_t, size_t>> iterations; // (loop, iteration)
    static const std::regex node_of(R"(_(\d+)(?:_[abx])?$)");
    std::smatch m;
    if (!ep || !std::regex_search(op_id, m, node_of)) {
      return iterations;
    }
    const loops_t &loops = ep->get_ctx().get_loops(ep->get_bdd());
    if (const auto entries_it = loops.nodes.find(std::stoull(m[1].str())); entries_it != loops.nodes.end()) {
      for (const loop_node_t &entry : entries_it->second) {
        if (entry.role == LoopNodeRole::Iteration) {
          iterations.insert({entry.loop, entry.iteration});
        }
      }
    }
    return iterations;
  };
  const auto another_iteration = [&](const compute_reuse_t &original) {
    const std::set<std::pair<size_t, size_t>> ours   = loop_iterations_of(op.id);
    const std::set<std::pair<size_t, size_t>> theirs = loop_iterations_of(original.op.id);
    bool same_loop                                   = false;
    for (const auto &[loop, iteration] : ours) {
      for (const auto &[their_loop, their_iteration] : theirs) {
        if (loop == their_loop) {
          same_loop = true;
          if (iteration == their_iteration) {
            return false;
          }
        }
      }
    }
    return same_loop;
  };
  const bool shares_loop_actions = ctx->get_tna().tna_config.properties.long_branches;
  if (const std::optional<compute_reuse_t> original = ctx->find_reusable_compute_op(canonical);
      original && !another_iteration(*original) && !operand_held_elsewhere(*original)) {
    const int stage_before = pipeline.get_placed_stage(original->action);
    // Another path's action later than a fresh op of this path would sit: reusing it would start
    // everything after this op later too (a pass's first ops waiting on another pass's last ones).
    int fresh_stage = -1;
    if (!same_path_of(*original) && !computed_on_this_path(original->action)) {
      const ComputeAction probe("probe_" + op.id, node->get_id(), {canonical});
      fresh_stage = pipeline.find_stage_for_compute_action(&probe, deps);
    }
    const bool later_than_fresh = fresh_stage >= 0 && fresh_stage < stage_before;
    const bool ok               = !later_than_fresh && (usable(*original) || movable(*original)) && place_call(*original);
    if (full_placer && Walk::enabled()) {
      std::cerr << "[reuse] " << op.id << " ~ " << original->op.id << " in " << original->action << "@" << stage_before
                << (same_path_of(*original) ? " (own path)" : "") << ": soonest " << soonest << " -> "
                << (ok                 ? (pipeline.get_placed_stage(original->action) == stage_before
                                              ? "reused"
                                              : "moved to " + std::to_string(pipeline.get_placed_stage(original->action)))
                    : later_than_fresh ? "declined (a fresh op fits at stage " + std::to_string(fresh_stage) + ")"
                                       : "declined (" + placement_status_to_string(move_status) + ")")
                << "\n";
    }
    if (ok) {
      return take(*original);
    }
  }

  // An iteration of an unrolled loop where one placed in another pass, or in another loop with the
  // same body, sits at the same key (loop_key_t): its action, when the operands line up.
  std::optional<loop_place_t> loop_place = ep ? find_loop_place(ep, node, op, pipeline.get_gress() == Gress::Egress) : std::optional<loop_place_t>();
  // The lookahead keys every iteration at offset 0: it assumes the sharing a plan that cuts the
  // loop at its period (loop_cut_due) achieves, which the search then builds, and it does so
  // without placing the whole loop at one offset per iteration, which fits nowhere and sent every
  // candidate to the controller before.
  if (loop_place && !full_placer) {
    loop_place->key.offset = 0;
  }
  if (loop_place) {
    if (const auto computed = ctx->find_loop_value(loop_place->loop, loop_place->iteration, loop_place->key.body_op);
        computed && computed->node != node->get_id()) {
      bool on_this_path = false;
      for (const BDDNode *ancestor = node->get_prev(); ancestor && !on_this_path; ancestor = ancestor->get_prev()) {
        on_this_path = ancestor->get_id() == computed->node;
      }
      if (const std::optional<compute_reuse_t> original = on_this_path ? ctx->get_compute_reuse(computed->op_id) : std::nullopt) {
        ctx->reuse_compute_op(canonical, *original, /*same_path=*/true);
        placed_ops.insert({op.id, original->action});
        GlobalStats::num_compute_ops_deduped++;
        return original->action;
      }
    }
    ctx->register_loop_value(loop_place->loop, loop_place->iteration, loop_place->key.body_op, node->get_id(), op.id);
  }
  if (loop_place && shares_loop_actions) {
    const loops_t &loops = ep->get_ctx().get_loops(ep->get_bdd());
    for (const compute_reuse_t &candidate : ctx->find_loop_originals(loop_place->key)) {
      const compute_reuse_t *original = &candidate;
      const compute_op_t theirs       = ctx->canonical_op(original->op);
      std::vector<loop_share_t> shares;
      bool lined_up = theirs.fn == canonical.fn && theirs.args.size() == canonical.args.size();
      for (size_t i = 0; lined_up && i < canonical.args.size(); i++) {
        lined_up = match_loop_operand(loops, ep->get_bdd(), ctx, loop_place->key.body, canonical.args[i], theirs.args[i], shares);
      }
      const std::optional<Gress> gress = pipeline.get_placed_gress(original->action);
      const int stage_before           = pipeline.get_placed_stage(original->action);
      bool ok                          = lined_up && gress && *gress == pipeline.get_gress() && soonest >= 0;
      std::string reason               = !lined_up                        ? "operands differ"
                                         : !gress                         ? "the original is not placed"
                                         : *gress != pipeline.get_gress() ? "the original is in the other gress"
                                         : soonest < 0                    ? "no stage satisfies the op's dependencies"
                                                                          : "";
      if (ok && stage_before < soonest) {
        move_status = pipeline.delay(original->action, deps);
        ok          = move_status == PlacementStatus::Success;
        if (!ok) {
          reason =
              "the op is ready at stage " + std::to_string(soonest) + ", and moving the original there: " + placement_status_to_string(move_status);
        }
      }
      if (full_placer && Walk::enabled()) {
        std::cerr << "[loop-reuse] " << op.id << " (loop " << loop_place->loop << " iteration " << loop_place->iteration << ", body op "
                  << loop_place->key.body_op << ", offset " << loop_place->key.offset << ") ~ " << original->op.id << " in " << original->action
                  << "@" << stage_before << ": "
                  << (ok ? "shared, " + std::to_string(shares.size()) + " field(s) shared" : "declined (" + reason + ")") << "\n";
        if (!lined_up) {
          for (size_t i = 0; i < canonical.args.size() && i < theirs.args.size(); i++) {
            std::cerr << "  ours   " << LibCore::expr_to_string(canonical.args[i], true) << "\n";
            std::cerr << "  theirs " << LibCore::expr_to_string(theirs.args[i], true) << "\n";
          }
        }
      }
      if (ok) {
        for (const loop_share_t &share : shares) {
          if (share.ours.symbol == share.theirs.symbol) {
            continue;
          }
          if (share.ours.role && !share.theirs.role) {
            ctx->set_loop_role(share.theirs.symbol, *share.ours.role);
          } else if (share.theirs.role && !share.ours.role) {
            ctx->set_loop_role(share.ours.symbol, *share.theirs.role);
          }
          ctx->share_loop_field(share.ours_expr, share.theirs_expr);
        }
        ctx->reuse_compute_op(canonical, *original, /*same_path=*/false);
        placed_ops.insert({op.id, original->action});
        GlobalStats::num_compute_ops_reused++;
        GlobalStats::num_compute_ops_loop_shared++;
        return original->action;
      }
    }
  }

  // The same shape, differing in plain values: reuse it once each of those reads one field on
  // both paths -- by naming when both paths compute the value, by a move placed ahead of the
  // shared action on the path that reads it from the packet or as a constant.
  for (const compute_shape_match_t &candidate : ctx->find_shape_matches(canonical, pass_actions(), own_actions)) {
    const compute_shape_match_t *match = &candidate;
    if (full_placer && Walk::enabled()) {
      std::cerr << "[shape] " << op.id << " ~ " << match->original.op.id << (usable(match->original) ? " usable" : " not usable (gress/stage)")
                << "\n";
    }
    // As for an exact match: another path's action later than a fresh op would sit starts this
    // path's later ops late too.
    int fresh_stage = -1;
    if (!computed_on_this_path(match->original.action)) {
      const ComputeAction probe("probe_" + op.id, node->get_id(), {canonical});
      fresh_stage = pipeline.find_stage_for_compute_action(&probe, deps);
    }
    if (fresh_stage >= 0 && fresh_stage < pipeline.get_placed_stage(match->original.action)) {
      if (full_placer && Walk::enabled()) {
        std::cerr << "[shape] " << op.id << " ~ " << match->original.op.id << " declined (a fresh op fits at stage " << fresh_stage << ")\n";
      }
      continue;
    }
    if (usable(match->original)) {
      const int shared_stage = pipeline.get_placed_stage(match->original.action);
      // Every move needs a stage of its own before the shared action, with a logical id to spare.
      // A move copies a plain value into the shared field, a slot of the chain: by the hash unit
      // when the value is a packet field or another call's (see is_hash_chain_node), by the ALU
      // when it is a constant.
      const auto move_kind  = [&](klee::ref<klee::Expr> from) { return LibCore::is_constant(from) ? ComputeOpKind::ALU : ComputeOpKind::Hash; };
      const auto move_stage = [&](klee::ref<klee::Expr> from, klee::ref<klee::Expr> to) -> int {
        const compute_op_t move_op{.id      = "move_" + to_string(to),
                                   .kind    = move_kind(from),
                                   .width   = to->getWidth(),
                                   .fn      = "",
                                   .args    = {},
                                   .out     = to,
                                   .in_hash = move_kind(from) == ComputeOpKind::Hash};
        const ComputeAction probe("select_" + to_string(to), node->get_id(), {move_op});
        const int stage = pipeline.find_stage_for_compute_action(&probe, {});
        return (stage >= 0 && stage < shared_stage) ? stage : -1;
      };
      // A match that needs a move is declined: the move writes the shared field's word, and the word
      // planner (TofinoSynthesizer::plan_value_homes) knows nothing of moves, so on the moving path
      // it hands that word to other values between the move and the shared action. Rewriting the
      // placed op has two more holes: a path that already reuses it gets no move, and an op holding
      // its value inline no longer finds it by name. All three computed a wrong hash.
      bool fits = match->moved_there.empty() && match->moved_here.empty();
      // Every value this match lines up has to end up in the shared action, or the claim that it
      // shares a field is one nothing will honour: the word assignment would look for it in a
      // field this path never writes.
      for (const auto &[theirs, ours] : match->aliased) {
        fits &= ctx->can_alias_symbol(ours, match->original.action, op.id);
      }
      for (const auto &[theirs, ours] : match->moved_there) {
        fits &= ctx->find_compute_move(ours).has_value() || move_stage(theirs, ours) >= 0;
      }
      for (const auto &[theirs, ours] : match->moved_here) {
        fits &= move_stage(ours, theirs) >= 0;
      }
      if (fits && place_call(match->original)) {
        const auto place_move = [&](klee::ref<klee::Expr> from, klee::ref<klee::Expr> to, const std::string &anchor) {
          const std::string move_id = "move_" + to_string(to);
          const compute_op_t move_op{.id      = move_id,
                                     .kind    = move_kind(from),
                                     .width   = to->getWidth(),
                                     .fn      = "",
                                     .args    = {from},
                                     .out     = to,
                                     .in_hash = move_kind(from) == ComputeOpKind::Hash};
          ComputeAction *action = new ComputeAction("select_" + to_string(to), node->get_id(), {move_op});
          ctx->place(node->get_id(), action, {});
          ctx->add_compute_move(compute_move_t{action->id, move_id, from, to, anchor});
        };
        for (const auto &[theirs, ours] : match->aliased) {
          ctx->alias_symbol(ours, theirs);
        }
        for (const auto &[theirs, ours] : match->moved_there) {
          if (!ctx->find_compute_move(ours)) {
            place_move(theirs, ours, match->original.op.id);
          }
          ctx->rewrite_compute_op(match->original.op.id, theirs, ours);
        }
        for (const auto &[theirs, ours] : match->moved_here) {
          place_move(ours, theirs, op.id);
          for (klee::ref<klee::Expr> &arg : canonical.args) {
            arg = LibCore::substitute_expr(arg, ours, theirs);
          }
        }
        canonical                                     = ctx->canonical_op(canonical);
        const std::optional<compute_reuse_t> original = ctx->find_reusable_compute_op(canonical);
        if (!original) {
          std::cerr << "[shape-dbg] op " << op.id << " fn=" << op.fn << " vs " << match->original.op.id << " (" << match->aliased.size()
                    << " aliased, " << match->moved_there.size() << " moved there, " << match->moved_here.size() << " moved here)\n";
          for (size_t i = 0; i < canonical.args.size(); i++) {
            std::cerr << "  ours[" << i << "]   " << LibCore::expr_to_string(canonical.args[i], true) << "\n";
            std::cerr << "  theirs[" << i << "] " << LibCore::expr_to_string(match->original.op.args[i], true) << "\n";
          }
          for (const auto &[t, o] : match->aliased) {
            std::cerr << "  aliased: theirs " << LibCore::expr_to_string(t, true) << " ours " << LibCore::expr_to_string(o, true) << "\n";
          }
          for (const auto &[t, o] : match->moved_there) {
            std::cerr << "  moved there: theirs " << LibCore::expr_to_string(t, true) << " ours " << LibCore::expr_to_string(o, true) << "\n";
          }
          for (const auto &[t, o] : match->moved_here) {
            std::cerr << "  moved here: theirs " << LibCore::expr_to_string(t, true) << " ours " << LibCore::expr_to_string(o, true) << "\n";
          }
        }
        assert_or_panic(original.has_value(), "A shape match did not turn into an exact one");
        GlobalStats::num_compute_ops_shape_shared++;
        return take(*original);
      }
    }
  }

  std::vector<DS_ID> candidates(actions.rbegin(), actions.rend());
  candidates.insert(candidates.end(), run.begin(), run.end());
  std::erase_if(candidates, [&](const DS_ID &candidate) { return !ctx->takes_loop_op(candidate, loop_place ? &loop_place->key : nullptr); });

  const DS_ID new_action_id                                  = "compute_" + op.id;
  const std::optional<TofinoContext::compute_op_plan_t> plan = ctx->plan_compute_op(candidates, new_action_id, op, deps);

  if (plan && plan->append) {
    ctx->append_compute_op(plan->action_id, canonical, deps);
    if (full_placer) {
      ctx->register_compute_op(canonical, plan->action_id,
                               pass_actions()); // Speculation only reads the registry: copying it per lookahead is what costs.
    }
    if (loop_place) {
      ctx->register_loop_op(loop_place->key, canonical, plan->action_id);
      ctx->mark_loop_action(plan->action_id, loop_place->key);
    }
    push_unique(actions, plan->action_id);
    placed_ops.insert({op.id, plan->action_id});
    if (!full_placer) {
      GlobalStats::num_spec_compute_appended++;
    }
    return plan->action_id;
  }

  ComputeAction *action = new ComputeAction(new_action_id, node->get_id(), {canonical});
  const bool fits       = full_placer ? ctx->can_place(action, deps) : (plan.has_value() && !plan->append);
  if (!fits) {
    std::stringstream ss;
    ss << "no stage takes " << op.id << " (" << (op.kind == ComputeOpKind::Hash ? "hash" : "alu") << ", " << action->get_hash_dist_units()
       << " hash-dist units, no run action can take it)";
    if (full_placer) {
      ss << ": " << placement_status_to_string(pipeline.can_place(action, deps));
    }
    ss << "; " << pipeline.describe_compute_capacity(deps);
    why = ss.str();
    delete action;
    return {};
  }

  ctx->place(node->get_id(), action, deps);
  if (full_placer) {
    ctx->register_compute_op(canonical, new_action_id, pass_actions());
  }
  if (loop_place) {
    ctx->register_loop_op(loop_place->key, canonical, new_action_id);
    ctx->mark_loop_action(new_action_id, loop_place->key);
  }
  actions.push_back(new_action_id);
  placed_ops.insert({op.id, new_action_id});
  if (!full_placer) {
    GlobalStats::num_spec_compute_new_action++;
  }
  return new_action_id;
}

namespace {

constexpr bits_t L4_PORTS_BITS = 32;

bool is_incremental_checksum_update(const Call *update) {
  const addr_t l4_hdr = LibCore::expr_addr_to_obj_addr(update->get_call().args.at("l4_header").expr);
  for (const BDDNode *node = update->get_prev(); node; node = node->get_prev()) {
    const Call *call_node = dynamic_cast<const Call *>(node);
    if (!call_node || call_node->get_call().function_name != "packet_borrow_next_chunk") {
      continue;
    }
    const LibBDD::call_t &call = call_node->get_call();
    if (LibCore::expr_addr_to_obj_addr(call.args.at("chunk").out) == l4_hdr) {
      return call.extra_vars.at("the_chunk").second->getWidth() == L4_PORTS_BITS;
    }
  }
  return false;
}

} // namespace

bool TofinoModuleFactory::updates_checksum_incrementally(const BDDNode *on_path) {
  const std::string update = "nf_set_rte_ipv4_udptcp_checksum";
  for (const BDDNode *node = on_path->get_prev(); node; node = node->get_prev()) {
    const Call *call_node = dynamic_cast<const Call *>(node);
    if (call_node && call_node->get_call().function_name == update && is_incremental_checksum_update(call_node)) {
      return true;
    }
  }
  for (const Call *ahead : on_path->get_future_functions({update})) {
    if (is_incremental_checksum_update(ahead)) {
      return true;
    }
  }
  return false;
}

bool TofinoModuleFactory::data_structure_call_ahead(const BDDNode *from) {
  // Calls backed by a data structure -- a table or a register. The egress control this backend
  // emits holds compute actions and nothing else, so a crossing taken while one of these is still
  // ahead strands it: the plan can then only spend a lap getting back to the ingress, or hand the
  // packet to the controller. Measured where crossing before a bloom filter's
  // vector_borrow had the lookahead offloading that one node 1500 times.
  static const std::unordered_set<std::string> ds_backed_calls{
      "vector_borrow",
      "vector_return",
      "vector_inc_or_swap",
      "vector_periodic_clear",
      "map_get",
      "map_put",
      "map_erase",
      "dchain_allocate_new_index",
      "dchain_free_index",
      "dchain_rejuvenate_index",
      "dchain_is_index_allocated",
      "cms_increment",
      "cms_count_min",
      "cms_periodic_cleanup",
      "bf_set",
      "bf_query",
      "tb_expire",
      "tb_trace",
      "tb_update_and_check",
      "tb_is_tracing",
      "lpm_lookup",
      "lpm_update",
      "cache_get",
      "cache_put",
      "decision_tree_predict",
      "expire_items_single_map",
      "expire_items_single_map_iteratively",
      "cht_find_preferred_available_backend",
  };
  std::vector<const BDDNode *> stack{from};
  std::unordered_set<bdd_node_id_t> seen;
  while (!stack.empty()) {
    const BDDNode *n = stack.back();
    stack.pop_back();
    if (!n || !seen.insert(n->get_id()).second) {
      continue;
    }
    if (n->get_type() == BDDNodeType::Call) {
      const LibBDD::Call *call    = static_cast<const LibBDD::Call *>(n);
      const std::string &function = call->get_call().function_name;
      // A vector_borrow that only writes, or a vector_return after a borrow that only read, does
      // nothing in the data plane (Ignore): the access happens at the other end of the pair.
      const bool idle = (function == "vector_borrow" && call->is_vector_write()) || (function == "vector_return" && call->is_vector_read());
      if (ds_backed_calls.contains(function) && !idle) {
        continue; // This way forward hits one; look at the others.
      }
    }
    if (n->get_type() == BDDNodeType::Route) {
      return false; // Reached a route without meeting one: a clean way forward exists.
    }
    if (n->get_type() == BDDNodeType::Branch) {
      const LibBDD::Branch *branch = static_cast<const LibBDD::Branch *>(n);
      stack.push_back(branch->get_on_true());
      stack.push_back(branch->get_on_false());
      continue;
    }
    if (!n->get_next()) {
      return false; // Ran out of nodes without meeting one.
    }
    stack.push_back(n->get_next());
  }
  return true;
}

std::optional<std::string> TofinoModuleFactory::loop_cut_due(const EP *ep, const BDDNode *node, const speculations_t *speculations,
                                                             const BDDNode *pass_start) {
  const loops_t &loops = ep->get_ctx().get_loops(ep->get_bdd());
  if (loops.loops.empty()) {
    return {};
  }
  const auto iterations_of = [&](bdd_node_id_t id) {
    std::vector<std::pair<size_t, size_t>> out;
    if (const auto found_it = loops.nodes.find(id); found_it != loops.nodes.end()) {
      for (const loop_node_t &entry : found_it->second) {
        if (entry.role == LoopNodeRole::Iteration) {
          out.emplace_back(entry.loop, entry.iteration);
        }
      }
    }
    return out;
  };
  // The iteration the pass placed last, and every iteration of its loop the pass holds.
  std::optional<std::pair<size_t, size_t>> last;
  std::set<size_t> held;
  const auto count = [&](bdd_node_id_t id) {
    for (const auto &[loop, iteration] : iterations_of(id)) {
      if (!last) {
        last = {loop, iteration};
      }
      if (loop == last->first) {
        held.insert(iteration);
      }
    }
  };
  // The lookahead's steps come first, back along the BDD, up to a pass boundary it predicted or
  // to the first node the plan itself placed; the plan's own nodes follow.
  bool boundary = false;
  if (speculations) {
    // A run's node info marks every node the run consumed with the run's own recirculation, so
    // the boundaries are the decisions that cut: their nodes, not the ones consumed after them.
    std::unordered_set<bdd_node_id_t> cuts;
    for (const spec_impl_lite_t &spec : speculations->speculations_per_node) {
      if (spec.recirculated || spec.fresh_context) {
        cuts.insert(spec.decision.node);
      }
    }
    for (const BDDNode *n = node->get_prev(); n; n = n->get_prev()) {
      if (!speculations->find_node_info(n->get_id())) {
        break;
      }
      if (cuts.contains(n->get_id()) || n == pass_start) {
        boundary = true;
        break;
      }
      count(n->get_id());
    }
  }
  for (const EPNode *ep_node = boundary ? nullptr : ep->get_leaf_ep_node_from_bdd_node(node); ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    if (!module) {
      continue;
    }
    if (module->get_type() == ModuleType::Tofino_Recirculate || module->get_type() == ModuleType::Tofino_SendToEgress) {
      break;
    }
    if (!module->get_node()) {
      continue;
    }
    count(module->get_node()->get_id());
  }
  if (!last) {
    return {};
  }
  const auto [loop, iteration]                      = *last;
  const std::vector<std::pair<size_t, size_t>> here = iterations_of(node->get_id());
  if (std::find(here.begin(), here.end(), *last) != here.end() || iteration + 1 >= loops.loops[loop].iterations.size()) {
    return {}; // Still in that iteration, or past the loop's last one.
  }
  std::set<size_t> step_groups;
  for (const LibBDD::loop_step_t &step : loops.loops[loop].steps) {
    step_groups.insert(step.after_iteration);
  }
  if (step_groups.empty()) {
    return {};
  }
  size_t period = std::numeric_limits<size_t>::max();
  for (auto it = step_groups.begin(); std::next(it) != step_groups.end(); ++it) {
    period = std::min(period, *std::next(it) - *it);
  }
  const bool at_step_group = step_groups.contains(iteration);
  if (at_step_group ? held.empty() : held.size() < period) {
    return {};
  }
  return "the pass holds " + std::to_string(held.size()) + " iteration(s) of loop " + std::to_string(loop) + " and iteration " +
         std::to_string(iteration) + (at_step_group ? " ends a period (a step group follows)" : " ends a period") + ": a cut is due";
}

namespace {

// Whether placing the step `node` computes places ops of its own before its op (operands that
// aren't plain values), which a failed step would leave behind.
bool step_has_computed_operands(const BDDNode *node) {
  const LibBDD::call_t &call = dynamic_cast<const Call *>(node)->get_call();
  if (LibBDD::is_unrolled_op(call)) {
    klee::ref<klee::Expr> value = LibBDD::unrolled_op_value(call);
    for (unsigned i = 0; i < value->getNumKids(); i++) {
      if (!LibCore::is_plain_value(value->getKid(i))) {
        return true;
      }
    }
    return false;
  }
  return !LibCore::is_plain_value(call.args.at("x").expr);
}

// Places the compute step `node` with the module the search would pick first for it: the
// arithmetic op, or the hash-unit rotate with the shift form as fallback.
std::optional<DS_ID> place_compute_node(TofinoModuleFactory::ComputeStepBuilder &builder, const EP *ep, const BDDNode *node,
                                        const speculations_t *speculations) {
  if (std::optional<DS_ID> out = ArithmeticOpFactory::place(builder, ep, node, speculations)) {
    return out;
  }
  if (std::optional<DS_ID> out = RotateLeftFactory::place(builder, ep, node, speculations)) {
    return out;
  }
  return RotateLeftShiftsFactory::place(builder, ep, node, speculations);
}

} // namespace

namespace {

bool leaves_room_to_end_the_pass(const Pipeline &pipeline, const DS_ID &step, int stages_after) {
  if (pipeline.get_gress() != Gress::Ingress) {
    return true;
  }
  const int next_stage = pipeline.get_soonest_stage_satisfying_all_dependencies({step});
  return next_stage >= 0 && next_stage + stages_after <= pipeline.properties.stages;
}

bool holds_structure_in_last_stages(const Pipeline &pipeline, int last_stages) {
  if (pipeline.get_gress() != Gress::Ingress) {
    return false;
  }
  const std::vector<Stage> &stages = pipeline.resources->stages;
  return std::any_of(stages.begin(), stages.end(), [&](const Stage &stage) {
    return stage.stage_id + last_stages >= pipeline.properties.stages && !stage.data_structures->empty();
  });
}

bool leaves_room_to_cross(const Context &ctx, const std::vector<DS_ID> &run, const EP *ep, const BDDNode *node) {
  if (TofinoModuleFactory::updates_checksum_incrementally(node)) {
    return false;
  }
  const Pipeline &pipeline = ctx.get_target_ctx<TofinoContext>()->get_tna().pipeline;
  if (pipeline.get_gress() != Gress::Ingress) {
    return true;
  }
  std::unordered_set<DS_ID> before = TofinoModuleFactory::get_crossing_deps(ep, node);
  if (!run.empty()) {
    before.insert(run.back());
  }
  const int crossing_stage = pipeline.get_soonest_stage_satisfying_all_dependencies(before);
  return crossing_stage >= 0 && crossing_stage + TofinoModuleFactory::STAGES_ENDING_A_CROSSING <= pipeline.properties.stages;
}

} // namespace

std::vector<klee::ref<klee::Expr>> TofinoModuleFactory::get_values_copied_into_recirculation_header(const EP *ep, const BDDNode *node) {
  std::unordered_set<std::string> predictions;
  for (const BDDNode *prev = node->get_prev(); prev; prev = prev->get_prev()) {
    const Call *call_node = dynamic_cast<const Call *>(prev);
    if (call_node && call_node->get_call().function_name == "decision_tree_predict") {
      for (const symbol_t &symbol : call_node->get_local_symbols().get()) {
        predictions.insert(symbol.name);
      }
    }
  }

  std::vector<klee::ref<klee::Expr>> copied;
  for (const symbol_t &symbol : get_relevant_dataplane_state(ep, node).get()) {
    if (symbol.name != "packet_chunks" && symbol.name != "next_time" && symbol.name != "DEVICE" && !predictions.contains(symbol.name)) {
      copied.push_back(symbol.expr);
    }
  }
  return copied;
}

namespace {

bool reads_ignored_borrow_before_its_update(const EP *ep, const BDDNode *node) {
  const Call *call_node = dynamic_cast<const Call *>(node);
  if (!call_node || !ep->has_active_leaf() || LibBDD::is_compute_call(node) || call_node->get_call().function_name == "vector_return") {
    return false;
  }
  const Symbols used = node->get_used_symbols();
  std::unordered_set<const BDDNode *> updated;
  for (const EPNode *ep_node = ep->get_active_leaf().node; ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    const Call *done     = module ? dynamic_cast<const Call *>(module->get_node()) : nullptr;
    if (!done) {
      continue;
    }
    if (done->get_call().function_name == "vector_return") {
      updated.insert(done->get_vector_borrow_from_return());
      continue;
    }
    if (module->get_type() != ModuleType::Tofino_Ignore || done->get_call().function_name != "vector_borrow" ||
        !used.has(done->get_local_symbol("vector_data").name) || updated.contains(done)) {
      continue;
    }
    bool feeds_the_update = false;
    for (const Call *vector_return : done->get_vector_returns_from_borrow()) {
      const std::unordered_set<std::string> written = symbol_t::get_symbols_names(vector_return->get_call().args.at("value").in);
      for (const symbol_t &produced : call_node->get_local_symbols().get()) {
        feeds_the_update |= written.contains(produced.name);
      }
    }
    if (!feeds_the_update) {
      return true;
    }
  }
  return false;
}

} // namespace

bool TofinoModuleFactory::can_continue_from(const EP *ep, const BDDNode *node, const impl_t &impl) const {
  if (ep->get_meta().processed_nodes.size() == impl.result->get_meta().processed_nodes.size()) {
    return true;
  }
  if (reads_ignored_borrow_before_its_update(ep, node)) {
    return false;
  }

  const Pipeline &before = ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().pipeline;
  const Pipeline &after  = impl.result->get_ctx().get_target_ctx<TofinoContext>()->get_tna().pipeline;

  if (&before.resources.get() == &after.resources.get()) {
    return true;
  }
  return can_open_paths_end_their_pass(impl.result.get());
}

bool TofinoModuleFactory::can_open_paths_end_their_pass(const EP *plan) const {
  const SingletonRandomEngine::Rewind rewind;
  std::vector<std::pair<ep_node_id_t, bdd_node_id_t>> paths;
  for (const EPLeaf &leaf : plan->get_active_leaves()) {
    if (leaf.node && leaf.next && leaf.node->get_module()->get_next_target() == TargetType::Tofino) {
      paths.emplace_back(leaf.node->get_id(), leaf.next->get_id());
    }
  }

  std::unique_ptr<EP> ended = std::make_unique<EP>(*plan);
  for (const auto &[ep_node, next_node] : paths) {
    size_t position = 0;
    for (const EPLeaf &leaf : ended->get_active_leaves()) {
      if (leaf.node && leaf.next && leaf.node->get_id() == ep_node && leaf.next->get_id() == next_node) {
        break;
      }
      position++;
    }
    if (position == ended->get_active_leaves().size()) {
      continue;
    }
    ended->activate_leaf(position);

    const BDDNode *next       = ended->get_next_node();
    TofinoContext *tofino_ctx = ended->get_mutable_ctx().get_mutable_target_ctx<TofinoContext>();
    const Route *route        = next->get_type() == BDDNodeType::Route ? dynamic_cast<const Route *>(next) : nullptr;
    const bool forwards       = route && route->get_operation() == RouteOp::Forward;
    const bool in_the_egress  = tofino_ctx->get_tna().pipeline.get_gress() != Gress::Ingress;
    if (route && in_the_egress) {
      continue;
    }
    if (route && !forwards) {
      if (!tofino_ctx->place_forwarding_table_after(TofinoContext::get_control_deps(ended.get(), next))) {
        return false;
      }
      continue;
    }

    const std::string statement = (forwards ? "forward_" : "recirculate_") + std::to_string(next->get_id());
    const std::vector<klee::ref<klee::Expr>> written =
        forwards ? std::vector<klee::ref<klee::Expr>>{route->get_dst_device()} : get_values_copied_into_recirculation_header(ended.get(), next);
    std::optional<compute_step_t> step = implement_compute_step(
        ended.get(), next, [&](ComputeStepBuilder &builder) { return place_statements(builder, ended.get(), next, statement, written, nullptr); },
        nullptr, 0);
    if (!step || !step->ep->get_mutable_ctx().get_mutable_target_ctx<TofinoContext>()->place_forwarding_table_after({step->action_id})) {
      return false;
    }
    ended = std::move(step->ep);
  }
  return true;
}

std::optional<spec_impl_t> TofinoModuleFactory::speculate_compute_run(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  struct attempt_t {
    Context ctx;
    std::vector<DS_ID> actions;
    std::unordered_map<std::string, std::string> produced;
    bdd_node_ids_t skip;
  };

  const auto attempt = [&](bool new_pass, bool new_gress = false) -> std::optional<attempt_t> {
    Context new_ctx           = speculations.ctx;
    TofinoContext *tofino_ctx = new_ctx.get_mutable_target_ctx<TofinoContext>();

    // The egress is a second pipeline's worth of stages on the same pass.
    if (new_gress) {
      tofino_ctx->get_mutable_tna().pipeline.cross_to_egress();
    } else if (new_pass) {
      // A new pass that is not a crossing is a recirculation: back through the ingress.
      tofino_ctx->get_mutable_tna().pipeline.back_to_ingress();
    } else {
      // The gress is the node's own pass's, as the search syncs it from each leaf's ancestry
      // (TofinoContext::sync_active_leaf): the lookahead visits nodes of several paths with one
      // context, and a crossing on one path must not charge the other path's ops to the egress.
      tofino_ctx->get_mutable_tna().pipeline.set_gress(crossed_this_pass(ep, node, speculations) ? Gress::Egress : Gress::Ingress);
    }
    ComputeStepBuilder builder{.node         = node,
                               .ctx          = tofino_ctx,
                               .run          = new_pass ? std::vector<DS_ID>{} : get_compute_run_actions(ep, node, speculations),
                               .full_placer  = false,
                               .new_pass     = new_pass,
                               .actions      = {},
                               .placed_ops   = {},
                               .path_actions = path_compute_actions(ep, &speculations),
                               .why          = {},
                               .ep           = ep};

    // The steps of the run see the ones placed before them (run_specs notes each as it goes).
    speculations_t run_specs = speculations;
    attempt_t result{std::move(new_ctx), {}, {}, {}};
    for (const BDDNode *n = node; n && LibBDD::is_compute_call(n); n = n->get_next()) {
      if (n != node && loop_cut_due(ep, n, &run_specs, new_pass ? node : nullptr)) {
        break; // The run stops at the pass boundary; the cut comes with the next step's speculation.
      }
      builder.node = n;

      // A step whose operand ops fit but whose own op doesn't must leave nothing behind: the
      // op is speculated again on its own, in a pass where the operands go elsewhere.
      std::optional<Context> ctx_before_step;
      std::vector<DS_ID> actions_before_step;
      std::unordered_map<std::string, DS_ID> placed_ops_before_step;
      const bool pass_nearly_full = holds_structure_in_last_stages(builder.ctx->get_tna().pipeline, 2 * STAGES_ENDING_A_CROSSING);
      if (step_has_computed_operands(n) || pass_nearly_full || builder.actions.empty()) {
        ctx_before_step        = result.ctx;
        actions_before_step    = builder.actions;
        placed_ops_before_step = builder.placed_ops;
      }

      std::optional<DS_ID> out = place_compute_node(builder, ep, n, &run_specs);
      if (out && !leaves_room_to_end_the_pass(builder.ctx->get_tna().pipeline, *out, STAGES_ENDING_AN_INGRESS_PASS)) {
        out.reset();
      }
      if (!out) {
        if (ctx_before_step) {
          result.ctx         = std::move(*ctx_before_step);
          builder.ctx        = result.ctx.get_mutable_target_ctx<TofinoContext>();
          builder.actions    = std::move(actions_before_step);
          builder.placed_ops = std::move(placed_ops_before_step);
        }
        if (n == node) {
          return {};
        }
        break; // The run stops here; this op recirculates when it is speculated on its own.
      }
      speculations_t::node_info_t info{ModuleType::Tofino_ArithmeticOp, true, new_pass && n == node, builder.actions, {}};
      for (const symbol_t &symbol : dynamic_cast<const Call *>(n)->get_local_symbols().get()) {
        result.produced[symbol.name] = *out;
        info.produced[symbol.name]   = *out;
      }
      run_specs.note(n->get_id(), info);
      if (n != node) {
        result.skip.insert(n->get_id());
      }
    }
    result.actions = builder.actions;
    return result;
  };

  // Where the plan would cut (loop_cut_due), the lookahead cuts too, the same way the search
  // does: the egress if this pass has not crossed and the crossing is not refused, else a lap.
  // Without it the lookahead runs a whole loop in one pass, a plan the search never builds, and
  // cannot tell a decision that makes the crossing possible from one that does not.
  const bool due                  = loop_cut_due(ep, node, &speculations).has_value();
  bool recirculated               = false;
  bool crossed                    = false;
  std::optional<attempt_t> result = due ? std::nullopt : attempt(false);

  const auto crossing_fits = [&]() { return leaves_room_to_cross(speculations.ctx, get_compute_run_actions(ep, node, speculations), ep, node); };

  if (!result && !crossed_this_pass(ep, node, speculations) && !(due && data_structure_call_ahead(node)) && crossing_fits()) {
    // The ingress is used up, but the egress is a second pipeline on the same pass: the same
    // fresh placement context a recirculation would give, without costing a lap.
    result  = attempt(true, /*new_gress=*/true);
    crossed = result.has_value();
  }

  if (!result) {
    // The pipeline is used up: the packet goes around once more, and the run waits for nothing
    // placed in the previous pass.
    result = attempt(true);
    if (!result) {
      return {};
    }

    const hit_rate_t node_hr = result->ctx.get_profiler().get_hr(node);
    const port_ingress_t eg  = ep->get_speculative_node_egress(node_hr, node, speculations);
    result->ctx.get_mutable_perf_oracle().add_recirculated_traffic(eg);
    recirculated = true;
    GlobalStats::num_spec_compute_recirculated++;
  }

  spec_impl_t spec_impl(decide(ep, node), result->ctx);
  spec_impl.fresh_context   = recirculated || crossed;
  spec_impl.recirculated    = recirculated;
  spec_impl.compute_step    = true;
  spec_impl.compute_actions = result->actions;
  spec_impl.produced        = result->produced;
  spec_impl.skip            = result->skip;
  return spec_impl;
}

std::optional<TofinoModuleFactory::compute_step_t> TofinoModuleFactory::implement_compute_step(const EP *ep, const BDDNode *node,
                                                                                               const compute_step_builder_fn_t &build,
                                                                                               std::string *why, int stages_after) const {
  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);
  TofinoContext *tofino_ctx  = new_ep->get_mutable_ctx().get_mutable_target_ctx<TofinoContext>();

  ComputeStepBuilder builder{.node         = node,
                             .ctx          = tofino_ctx,
                             .run          = get_compute_run_actions(ep),
                             .full_placer  = true,
                             .new_pass     = false,
                             .actions      = {},
                             .placed_ops   = {},
                             .path_actions = path_compute_actions(ep, nullptr),
                             .why          = {},
                             .ep           = ep};
  const std::optional<DS_ID> out = build(builder);
  if (!out) {
    if (why) {
      *why = builder.why.empty() ? "the step's ops could not be placed" : builder.why;
    }
    return {};
  }
  if (!leaves_room_to_end_the_pass(tofino_ctx->get_tna().pipeline, *out, stages_after)) {
    if (why) {
      *why = "the pass would have no stage left to end in";
    }
    return {};
  }

  return compute_step_t{std::move(new_ep), *out};
}

std::optional<DS_ID> TofinoModuleFactory::place_statements(ComputeStepBuilder &builder, const EP *ep, const BDDNode *node, const std::string &id,
                                                           const std::vector<klee::ref<klee::Expr>> &reads, const speculations_t *speculations) {
  std::unordered_set<DS_ID> deps = TofinoContext::get_control_deps(ep, node, speculations);
  for (klee::ref<klee::Expr> read : reads) {
    if (read.isNull()) {
      continue;
    }
    const std::unordered_set<DS_ID> producers =
        speculations ? TofinoContext::get_dataflow_deps(ep, node, read, *speculations) : TofinoContext::get_dataflow_deps(ep, node, read);
    deps.insert(producers.begin(), producers.end());
  }

  return builder.place({.id      = id,
                        .kind    = ComputeOpKind::ALU,
                        .width   = 8,
                        .fn      = "", // never shared with another path's
                        .args    = {},
                        .out     = nullptr,
                        .in_hash = false},
                       deps);
}

std::optional<spec_impl_t> TofinoModuleFactory::speculate_compute_step(const EP *ep, const BDDNode *node, const compute_step_builder_fn_t &build,
                                                                       const speculations_t &speculations, int stages_after) const {
  struct attempt_t {
    Context ctx;
    std::vector<DS_ID> actions;
    DS_ID out;
  };

  const auto attempt = [&](bool new_pass, bool new_gress = false) -> std::optional<attempt_t> {
    Context new_ctx           = speculations.ctx;
    TofinoContext *tofino_ctx = new_ctx.get_mutable_target_ctx<TofinoContext>();

    // The egress is a second pipeline's worth of stages on the same pass.
    if (new_gress) {
      tofino_ctx->get_mutable_tna().pipeline.cross_to_egress();
    } else if (new_pass) {
      // A new pass that is not a crossing is a recirculation: back through the ingress.
      tofino_ctx->get_mutable_tna().pipeline.back_to_ingress();
    } else {
      // The gress is the node's own pass's, as the search syncs it from each leaf's ancestry
      // (TofinoContext::sync_active_leaf): the lookahead visits nodes of several paths with one
      // context, and a crossing on one path must not charge the other path's ops to the egress.
      tofino_ctx->get_mutable_tna().pipeline.set_gress(crossed_this_pass(ep, node, speculations) ? Gress::Egress : Gress::Ingress);
    }
    ComputeStepBuilder builder{.node         = node,
                               .ctx          = tofino_ctx,
                               .run          = new_pass ? std::vector<DS_ID>{} : get_compute_run_actions(ep, node, speculations),
                               .full_placer  = false,
                               .new_pass     = new_pass,
                               .actions      = {},
                               .placed_ops   = {},
                               .path_actions = path_compute_actions(ep, &speculations),
                               .why          = {},
                               .ep           = ep};
    const std::optional<DS_ID> out = build(builder);
    if (!out) {
      return {};
    }
    if (!leaves_room_to_end_the_pass(tofino_ctx->get_tna().pipeline, *out, stages_after)) {
      return {};
    }
    return attempt_t{std::move(new_ctx), builder.actions, *out};
  };

  bool recirculated               = false;
  bool crossed                    = false;
  std::optional<attempt_t> result = attempt(false);

  const std::vector<DS_ID> run = get_compute_run_actions(ep, node, speculations);
  const bool crossing_fits     = leaves_room_to_cross(speculations.ctx, run, ep, node);
  if (!result && !crossed_this_pass(ep, node, speculations) && crossing_fits) {
    // A fresh placement context for free, in the egress, before paying for a lap.
    result  = attempt(true, /*new_gress=*/true);
    crossed = result.has_value();
  }

  if (!result) {
    // The pipeline is used up: the packet goes around once more, and the step waits for
    // nothing placed in the previous pass.
    result = attempt(true);
    if (!result) {
      return {};
    }

    const hit_rate_t node_hr = result->ctx.get_profiler().get_hr(node);
    result->ctx.get_mutable_perf_oracle().add_recirculated_traffic(ep->get_speculative_node_egress(node_hr, node, speculations));
    recirculated = true;
    GlobalStats::num_spec_compute_recirculated++;
  }

  spec_impl_t spec_impl(decide(ep, node), result->ctx);
  spec_impl.fresh_context   = recirculated || crossed;
  spec_impl.recirculated    = recirculated;
  spec_impl.compute_step    = true;
  spec_impl.compute_actions = result->actions;
  if (const Call *call_node = dynamic_cast<const Call *>(node)) {
    for (const symbol_t &symbol : call_node->get_local_symbols().get()) {
      spec_impl.produced[symbol.name] = result->out;
    }
  }

  return spec_impl;
}

Symbols TofinoModuleFactory::get_relevant_dataplane_state(const EP *ep, const BDDNode *node) {
  const bdd_node_ids_t &roots = ep->get_target_roots(TargetType::Tofino);

  Symbols generated_symbols = node->get_prev_symbols(roots);
  generated_symbols.add(ep->get_bdd()->get_device());
  generated_symbols.add(ep->get_bdd()->get_time());

  Symbols future_used_symbols;
  node->visit_nodes([&future_used_symbols](const BDDNode *future_node) {
    const Symbols local_future_symbols = future_node->get_used_symbols();
    future_used_symbols.add(local_future_symbols);
    return BDDNodeVisitAction::Continue;
  });

  return generated_symbols.intersect(future_used_symbols);
}

void TofinoModuleFactory::speculate_sending_to_controller(const EP *ep, const BDDNode *node, Context &ctx, const speculations_t &speculations,
                                                          hit_rate_t relative_hr_sent_to_controller, bool local_recirculation_decision,
                                                          addr_t cached_map, u32 cache_capacity) {
  const Profiler &profiler       = ctx.get_profiler();
  const hit_rate_t node_hr       = profiler.get_hr(node);
  const hit_rate_t controller_hr = node_hr * relative_hr_sent_to_controller.value;

  port_ingress_t controller_node_egress = ep->get_speculative_node_egress(controller_hr, node, speculations, local_recirculation_decision);

  ctx.get_mutable_perf_oracle().add_controller_traffic(controller_node_egress);

  const bool waiting_packets_forwarded = SendToControllerFactory::is_waiting_traffic_forwarded(ep, node, node);
  if (waiting_packets_forwarded) {
    ctx.get_mutable_perf_oracle().add_controller_traffic_forwarded_past_gate(controller_hr);
  }
  if (std::optional<controller_state_updates_t> updates = get_fcfs_cache_controller_state_updates(ep, ctx, node, cached_map, cache_capacity)) {
    updates->waiting_packets_lost = !waiting_packets_forwarded;
    ctx.get_mutable_perf_oracle().add_controller_state_updates(*updates);
  }

  node->visit_nodes([&ctx, relative_hr_sent_to_controller, controller_node_egress](const BDDNode *future_node) {
    if (future_node->get_type() != BDDNodeType::Route) {
      return BDDNodeVisitAction::Continue;
    }

    const Route *route_node = dynamic_cast<const Route *>(future_node);

    const fwd_stats_t fwd_stats                       = ctx.get_profiler().get_fwd_stats(route_node);
    const std::unordered_set<u16> candidate_fwd_ports = ctx.get_profiler().get_candidate_fwd_ports(route_node);

    switch (fwd_stats.operation) {
    case RouteOp::Forward: {
      for (const u16 device : candidate_fwd_ports) {
        const hit_rate_t dev_hr = fwd_stats.ports.at(device) * relative_hr_sent_to_controller.value;
        if (dev_hr == 0_hr) {
          continue;
        }

        port_ingress_t node_egress;
        node_egress.controller = dev_hr;

        ctx.get_mutable_perf_oracle().add_fwd_traffic(device, node_egress);
      }
    } break;
    case RouteOp::Drop: {
      ctx.get_mutable_perf_oracle().add_controller_dropped_traffic(fwd_stats.drop * relative_hr_sent_to_controller.value);
    } break;
    case RouteOp::Broadcast: {
      for (const auto &[device, _] : fwd_stats.ports) {
        port_ingress_t node_egress;
        node_egress.controller = fwd_stats.ports.at(device) * relative_hr_sent_to_controller.value;
        ctx.get_mutable_perf_oracle().add_fwd_traffic(device, node_egress);
      }
    } break;
    }

    return BDDNodeVisitAction::Continue;
  });

  ctx.get_mutable_profiler().scale(node->get_ordered_branch_constraints(), (1_hr - relative_hr_sent_to_controller).value);
}

std::unordered_set<bdd_node_id_t> TofinoModuleFactory::get_ifs_skipped_by_hash(const EP *ep, const BDDNode *node, klee::ref<klee::Expr> in,
                                                                               const EPNode *from) {
  const bdd_node_id_t id = node->get_id();
  const auto same_hash   = [id](const BDDNode *other_arm) { return other_arm->get_node_by_id(id) != nullptr; };
  return TofinoContext::get_ifs_skipped_by_lookup(ep, node, {in}, same_hash, nullptr, from);
}

namespace {

bool only_reads(klee::ref<klee::Expr> expr) {
  const klee::Expr::Kind kind = expr->getKind();
  if (kind == klee::Expr::Constant || kind == klee::Expr::Read) {
    return true;
  }
  if (kind != klee::Expr::Concat && kind != klee::Expr::Extract) {
    return false;
  }
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    if (!only_reads(expr->getKid(i))) {
      return false;
    }
  }
  return true;
}

klee::ref<klee::Expr> strip_low_bits_selection(klee::ref<klee::Expr> expr) {
  while (true) {
    const klee::Expr::Kind kind = expr->getKind();
    const bool low_bits         = kind == klee::Expr::Extract && llvm::dyn_cast<klee::ExtractExpr>(expr.get())->offset == 0;
    const bool masked           = kind == klee::Expr::And && (LibCore::is_constant(expr->getKid(0)) || LibCore::is_constant(expr->getKid(1)));
    if (kind == klee::Expr::ZExt || low_bits) {
      expr = expr->getKid(0);
    } else if (masked) {
      expr = LibCore::is_constant(expr->getKid(0)) ? expr->getKid(1) : expr->getKid(0);
    } else {
      return expr;
    }
  }
}

constexpr std::string_view HASH_FUNCTION_NAME_PART = "hash";

bool is_hash_result(const BDDNode *node, const std::string &symbol) {
  for (const BDDNode *n = node->get_prev(); n; n = n->get_prev()) {
    if (n->get_type() != BDDNodeType::Call) {
      continue;
    }
    const LibBDD::call_t &call = dynamic_cast<const LibBDD::Call *>(n)->get_call();
    if (!call.ret.isNull() && LibCore::is_readLSB_of_symbol(call.ret, symbol)) {
      return call.function_name.find(HASH_FUNCTION_NAME_PART) != std::string::npos;
    }
  }
  return false;
}

} // namespace

bool TofinoModuleFactory::is_hash_input_copied(klee::ref<klee::Expr> in, bool symmetric) { return symmetric || !only_reads(in); }

bool TofinoModuleFactory::is_register_index_copied(const BDDNode *node, klee::ref<klee::Expr> index) {
  if (LibCore::is_constant(index) || LibCore::is_readLSB(index)) {
    return false;
  }
  std::string symbol;
  return !LibCore::is_readLSB(strip_low_bits_selection(index), symbol) || !is_hash_result(node, symbol);
}

std::unordered_set<DS_ID> TofinoModuleFactory::get_hash_deps(const EP *ep, const BDDNode *node, klee::ref<klee::Expr> in) {
  std::unordered_set<DS_ID> deps = TofinoContext::get_dataflow_deps(ep, node, in);
  deps.merge(TofinoContext::get_control_deps(ep, node, nullptr, get_ifs_skipped_by_hash(ep, node, in)));
  return deps;
}

} // namespace Tofino
} // namespace LibSynapse