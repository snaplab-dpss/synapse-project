#include <LibSynapse/Modules/ModuleFactory.h>
#include <LibSynapse/Walk.h>
#include <LibSynapse/Target.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibBDD/Reorder.h>
#include <LibBDD/Visitors/BDDVisualizer.h>
#include <LibCore/Expr.h>
#include <LibCore/Debug.h>
#include <LibSynapse/GlobalStats.h>

#include <chrono>

namespace LibSynapse {

using LibBDD::anchor_info_t;
using LibBDD::bdd_node_id_t;
using LibBDD::BDDNode;
using LibBDD::BDDNodeType;
using LibBDD::Branch;
using LibBDD::reorder_op_t;
using LibBDD::reordered_bdd_t;
using LibBDD::Route;
using LibBDD::RouteOp;
using LibBDD::symbol_translation_t;

using LibCore::dbg_mode_active;

using std::chrono::duration_cast;
using std::chrono::microseconds;
using std::chrono::steady_clock;

namespace {
bool can_process_platform(const EP *ep, TargetType target) {
  TargetType current_target = ep->get_active_target();
  return current_target == target;
}

void build_node_translations(translator_t &next_nodes_translator, translator_t &processed_nodes_translator, const BDD *old_bdd,
                             const reorder_op_t &op) {
  next_nodes_translator[op.evicted_id] = op.candidate_info.id;

  for (bdd_node_id_t sibling_id : op.candidate_info.siblings) {
    if (sibling_id == op.candidate_info.id) {
      continue;
    }

    processed_nodes_translator[sibling_id] = op.candidate_info.id;

    const BDDNode *sibling = old_bdd->get_node_by_id(sibling_id);
    assert(sibling->get_type() != BDDNodeType::Branch && "Branches not supported");

    const BDDNode *replacement = sibling->get_next();

    if (!replacement) {
      continue;
    }

    next_nodes_translator[sibling_id] = replacement->get_id();
  }
}

anchor_info_t get_anchor_info(const EP *ep) {
  const BDDNode *next = ep->get_next_node();
  assert(next && "Next node not found");

  const BDDNode *anchor = next->get_prev();
  assert(anchor && "Anchor node not found");

  if (anchor->get_type() != BDDNodeType::Branch) {
    return {anchor->get_id(), true};
  }

  const Branch *branch = dynamic_cast<const Branch *>(anchor);

  if (branch->get_on_true() == next) {
    return {anchor->get_id(), true};
  }

  assert(branch->get_on_false() == next && "Next node not found in the branch");
  return {anchor->get_id(), false};
}

std::vector<std::unique_ptr<EP>> get_reordered(const EP *ep, bool assert_integrity) {
  const BDDNode *next = ep->get_next_node();
  if (!next) {
    return {};
  }

  const BDDNode *node = next->get_prev();
  if (!node) {
    return {};
  }

  const anchor_info_t anchor_info     = get_anchor_info(ep);
  const BDD *bdd                      = ep->get_bdd();
  const bool allow_shape_altering_ops = false;

  std::vector<std::unique_ptr<EP>> reordered;
  const steady_clock::time_point t_ops  = steady_clock::now();
  std::vector<reordered_bdd_t> new_bdds = reorder(bdd, anchor_info, allow_shape_altering_ops);
  GlobalStats::time_reorder_ops += duration_cast<microseconds>(steady_clock::now() - t_ops).count();
  if (Walk::enabled()) {
    std::vector<bdd_node_id_t> candidates;
    for (const reordered_bdd_t &new_bdd : new_bdds) {
      candidates.push_back(new_bdd.op.candidate_info.id);
    }
    Walk::reorder_candidates(anchor_info.id, anchor_info.direction, candidates);
  }
  GlobalStats::num_reorder_ops += new_bdds.size();
  const steady_clock::time_point t_eps = steady_clock::now();
  for (reordered_bdd_t &new_bdd : new_bdds) {
    const bool is_ancestor     = false;
    std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep, is_ancestor);

    EP::translation_data_t translation_data{
        .reordered_node             = new_bdd.bdd->get_node_by_id(new_bdd.op.candidate_info.id),
        .next_nodes_translator      = {},
        .processed_nodes_translator = {},
    };

    build_node_translations(translation_data.next_nodes_translator, translation_data.processed_nodes_translator, bdd, new_bdd.op);
    assert(!new_bdd.op2.has_value() && "Not supported");

    new_ep->replace_bdd(std::move(new_bdd.bdd), translation_data);

    if (assert_integrity) {
      new_ep->assert_integrity();
    }

    reordered.push_back(std::move(new_ep));
  }
  GlobalStats::time_reorder_eps += duration_cast<microseconds>(steady_clock::now() - t_eps).count();

  return reordered;
}
} // namespace

decision_t ModuleFactory::decide(const EP *ep, const BDDNode *node, std::unordered_map<std::string, i32> params) const {
  return decision_t(ep, node->get_id(), type, params);
}

std::vector<impl_t> ModuleFactory::decline(const std::string &reason) const {
  Walk::declined(this, reason);
  return {};
}

impl_t ModuleFactory::implement(const EP *ep, const BDDNode *node, std::unique_ptr<EP> result, std::unordered_map<std::string, i32> params) const {
  return impl_t(decide(ep, node, params), std::move(result), false);
}

std::vector<impl_t> ModuleFactory::implement(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager, bool reorder_bdd,
                                             bool assert_integrity) const {
  if (!can_process_platform(ep, target)) {
    return {};
  }

  auto consumed_bdd_node = [ep](const impl_t &impl) -> bool {
    return ep->get_meta().processed_nodes.size() != impl.result->get_meta().processed_nodes.size();
  };

  steady_clock::time_point begin = steady_clock::now();

  std::vector<impl_t> implementations;
  for (impl_t &internal_decision : process_node(ep, node, symbol_manager)) {
    if (assert_integrity) {
      internal_decision.result->assert_integrity();
    }
    if (!can_continue_from(ep, node, internal_decision)) {
      decline("the target could not carry on from the plan");
      continue;
    }
    implementations.push_back(std::move(internal_decision));
  }

  steady_clock::time_point end = steady_clock::now();
  if (!implementations.empty()) {
    GlobalStats::total_time_spent_generating_execution_plans += duration_cast<microseconds>(end - begin).count();
  }

  if (!reorder_bdd) {
    return implementations;
  }

  std::vector<impl_t> reordered_implementations;
  for (const impl_t &impl : implementations) {
    // This prevents the problem of reordering when the BDD node was not consumed.
    // That was problematic, as the EP node leaf would point to a BDD node that was now in the future.
    if (!consumed_bdd_node(impl)) {
      continue;
    }

    for (std::unique_ptr<EP> &reordered_ep : get_reordered(impl.result.get(), assert_integrity)) {
      reordered_ep->get_mutable_meta().reordered_nodes++;
      impl_t new_implementation(impl.decision, std::move(reordered_ep), true);
      reordered_implementations.push_back(std::move(new_implementation));
    }
  }

  std::vector<impl_t> final_implementations;
  final_implementations.reserve(implementations.size() + reordered_implementations.size());
  final_implementations.insert(final_implementations.end(), std::make_move_iterator(implementations.begin()),
                               std::make_move_iterator(implementations.end()));
  final_implementations.insert(final_implementations.end(), std::make_move_iterator(reordered_implementations.begin()),
                               std::make_move_iterator(reordered_implementations.end()));

  return final_implementations;
}

} // namespace LibSynapse