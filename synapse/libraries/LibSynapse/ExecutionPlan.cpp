#include <LibSynapse/SpeculationScope.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Modules/Module.h>
#include <LibSynapse/Modules/ModuleFactory.h>
#include <LibSynapse/GlobalStats.h>
#include <LibSynapse/Modules/ModuleFactory.h>
#include <LibCore/Expr.h>
#include <LibCore/Solver.h>
#include <LibCore/Debug.h>

#include <algorithm>
#include <chrono>
#include <limits>

namespace LibSynapse {

namespace {

constexpr const pps_t STABLE_TPUT_PRECISION{500};
constexpr const pps_t TPUT_PRECISION{500};
// Below this fraction of the traffic a node is cold: tie-breaks there skip the lookahead.
const hit_rate_t COLD_NODE_HIT_RATE{1e-3};

using LibBDD::BDDNodeType;
using LibBDD::BDDNodeVisitAction;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;
using LibCore::pps2bps;
using LibCore::tput2str;

using std::chrono::duration_cast;
using std::chrono::microseconds;
using std::chrono::steady_clock;

bdd_node_ids_t filter_away_nodes(const bdd_node_ids_t &nodes, const bdd_node_ids_t &filter) {
  bdd_node_ids_t result;

  for (bdd_node_id_t node_id : nodes) {
    if (filter.find(node_id) == filter.end()) {
      result.insert(node_id);
    }
  }

  return result;
}

ep_id_t ep_id_counter = 0;

void delete_all_unused_vector_key_operations_from_bdd(BDD *bdd) {
  // 1. Get all map operations.
  // 2. Remove all vector operations storing the key.
  std::unordered_set<addr_t> maps;

  bdd->get_root()->visit_nodes([&maps](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    if (call.function_name != "map_get" && call.function_name != "map_put" && call.function_name != "map_erase") {
      return BDDNodeVisitAction::Continue;
    }

    klee::ref<klee::Expr> obj_expr = call.args.at("map").expr;
    const addr_t obj               = expr_addr_to_obj_addr(obj_expr);

    maps.insert(obj);

    return BDDNodeVisitAction::Continue;
  });

  // There are more efficient ways of doing this (that don't involve traversing the entire BDD every single time), but this is a quick and
  // dirty way of doing it.
  for (addr_t map : maps) {
    bdd->delete_vector_key_operations(map);
  }
}

BDD *setup_bdd(const BDD &bdd) {
  BDD *new_bdd = new BDD(bdd);
  delete_all_unused_vector_key_operations_from_bdd(new_bdd);
  return new_bdd;
}

std::set<ep_id_t> update_ancestors(const EP &other, bool is_ancestor) {
  std::set<ep_id_t> ancestors = other.get_ancestors();

  if (is_ancestor) {
    ancestors.insert(other.get_id());
  }

  return ancestors;
}

std::string spec2str(const spec_impl_lite_t &speculation, const BDD *bdd) {
  std::stringstream ss;

  ss << speculation.decision.module;
  ss << " ";
  // The step's pass and target: a recirculated step began a lap, a fresh one a new placement
  // context (the egress, or the lap), and a next target of another target sends the rest there.
  if (speculation.recirculated) {
    ss << "[recirc] ";
  } else if (speculation.fresh_context) {
    ss << "[fresh] ";
  }
  if (speculation.next_target.has_value()) {
    ss << "-> " << speculation.next_target.value() << " ";
  }
  if (!speculation.skip.empty()) {
    ss << "skip={";
    for (bdd_node_id_t skip : speculation.skip)
      ss << skip << ",";
    ss << "} ";
  }
  ss << "(" << bdd->get_node_by_id(speculation.decision.node)->dump(true, true) << ")";

  return ss.str();
}

std::string speculations2str(const EP *ep, const std::vector<spec_impl_lite_t> &speculations) {
  std::stringstream ss;

  ss << "Speculating EP " << ep->get_id() << ":\n";
  for (const spec_impl_lite_t &speculation : speculations) {
    ss << "  " << spec2str(speculation, ep->get_bdd()) << "\n";
  }
  ss << "\n";

  return ss.str();
}

} // namespace

EP::EP(const BDD &_bdd, const TargetsView &_targets, const targets_config_t &_targets_config, const Profiler &_profiler)
    : id(ep_id_counter++), bdd(setup_bdd(_bdd)), root(), targets(_targets), ctx(bdd.get(), _targets, _targets_config, _profiler),
      meta(bdd.get(), targets) {
  TargetType initial_target     = targets.get_initial_target().type;
  targets_roots[initial_target] = bdd_node_ids_t({bdd->get_root()->get_id()});

  for (const TargetView &target : targets.elements) {
    if (target.type != initial_target) {
      targets_roots[target.type] = bdd_node_ids_t();
    }
  }

  active_leaves.emplace_back(nullptr, bdd->get_root());
}

EP::EP(const EP &other, bool is_ancestor)
    : id(ep_id_counter++), bdd(other.bdd), root(other.root ? other.root->clone(true) : nullptr), targets(other.targets),
      ancestors(update_ancestors(other, is_ancestor)), targets_roots(other.targets_roots), ctx(other.ctx), meta(other.meta) {
  if (!root) {
    assert(other.active_leaves.size() == 1 && "No root and multiple leaves.");
    active_leaves.emplace_back(nullptr, bdd->get_root());
    return;
  }

  for (const EPLeaf &leaf : other.active_leaves) {
    EPNode *leaf_node = root->get_mutable_node_by_id(leaf.node->get_id());
    assert(leaf_node && "Leaf node not found in the cloned tree.");
    active_leaves.emplace_back(leaf_node, leaf.next);
  }

  sort_leaves();
}

std::vector<const EPNode *> EP::get_prev_nodes() const {
  std::vector<const EPNode *> prev_nodes;

  EPLeaf current     = get_active_leaf();
  const EPNode *node = current.node;

  while (node) {
    prev_nodes.push_back(node);
    node = node->get_prev();
  }

  return prev_nodes;
}

std::vector<const EPNode *> EP::get_prev_nodes_of_current_target() const {
  std::vector<const EPNode *> prev_nodes;

  TargetType target  = get_active_target();
  EPLeaf current     = get_active_leaf();
  const EPNode *node = current.node;

  while (node) {
    const Module *module = node->get_module();

    if (module->get_target() != target) {
      break;
    }

    prev_nodes.push_back(node);
    node = node->get_prev();
  }

  return prev_nodes;
}

std::vector<const EPNode *> EP::get_nodes_by_type(const std::unordered_set<ModuleType> &types) const {
  std::vector<const EPNode *> found;

  if (!root) {
    return found;
  }

  root->visit_nodes([&found, &types](const EPNode *node) {
    const Module *module = node->get_module();
    assert(module && "BDDNode without a module");

    if (types.find(module->get_type()) != types.end()) {
      found.push_back(node);
    }

    return EPNodeVisitAction::Continue;
  });

  return found;
}

code_path_t EP::get_cpu_code_path(const EPNode *ep_node) const {
  std::vector<const EPNode *> handoffs = get_nodes_by_type({ModuleType::Tofino_SendToController});

  // By id rather than by visit order, so the number does not move if the walk ever changes.
  std::sort(handoffs.begin(), handoffs.end(), [](const EPNode *a, const EPNode *b) { return a->get_id() < b->get_id(); });

  for (size_t i = 0; i < handoffs.size(); i++) {
    if (handoffs[i] == ep_node) {
      assert(i <= std::numeric_limits<code_path_t>::max() && "More controller hand-offs than the cpu header can address");
      return static_cast<code_path_t>(i);
    }
  }

  panic("EP node %lu is not a controller hand-off", ep_node->get_id());
}

bool EP::has_target(TargetType type) const {
  auto found_it = std::find_if(targets.elements.begin(), targets.elements.end(), [type](const TargetView &target) { return target.type == type; });

  return found_it != targets.elements.end();
}

const BDDNode *EP::get_next_node() const {
  if (!has_active_leaf()) {
    return nullptr;
  }

  EPLeaf active_leaf = get_active_leaf();
  return active_leaf.next;
}

EPLeaf EP::pop_active_leaf() {
  assert(!active_leaves.empty() && "No active leaf");
  const EPLeaf leaf = active_leaves.front();
  active_leaves.pop_front();
  return leaf;
}

TargetType EP::get_active_target() const {
  if (!root) {
    return targets.get_initial_target().type;
  }

  assert(has_active_leaf() && "No active leaf");
  EPLeaf active_leaf = get_active_leaf();

  return active_leaf.node->get_module()->get_next_target();
}

void EP::process_leaf(const BDDNode *next_node) {
  clear_caches();

  const TargetType current_target = get_active_target();
  const EPLeaf active_leaf        = pop_active_leaf();

  meta.process_node(active_leaf.next, current_target);
  meta.depth++;

  if (next_node) {
    active_leaves.emplace_back(active_leaf.node, next_node);
    sort_leaves();
  }
}

void EP::process_leaf(EPNode *new_node, const std::vector<EPLeaf> &new_leaves, BDDNodeMarking bdd_node_marking) {
  clear_caches();

  const TargetType current_target = get_active_target();
  const EPLeaf active_leaf        = pop_active_leaf();

  if (!root) {
    root = std::unique_ptr<EPNode>(new_node);
  } else {
    active_leaf.node->set_children(new_node);
    new_node->set_prev(active_leaf.node);
  }

  const bool process_node = (bdd_node_marking == BDDNodeMarking::Processed);

  meta.update(active_leaf, new_node, process_node);
  meta.depth++;

  for (const EPLeaf &new_leaf : new_leaves) {
    if (!new_leaf.next) {
      continue;
    }

    if (new_leaf.node != new_node) {
      meta.update(active_leaf, new_leaf.node, process_node);
    }

    const Module *module             = new_leaf.node->get_module();
    const TargetType next_target     = module->get_next_target();
    const bdd_node_id_t next_node_id = new_leaf.next->get_id();

    if (next_target != current_target) {
      targets_roots[next_target].insert(next_node_id);
    }
  }

  for (const EPLeaf &new_leaf : new_leaves) {
    if (new_leaf.next) {
      active_leaves.push_back(new_leaf);
    }
  }

  sort_leaves();
}

void EP::replace_bdd(std::unique_ptr<BDD> new_bdd) {
  clear_caches();
  ctx.invalidate_loops();

  for (EPLeaf &leaf : active_leaves) {
    assert(leaf.next && "Active leaf without a next node");

    const bdd_node_id_t leaf_id = leaf.next->get_id();
    const BDDNode *new_node     = new_bdd->get_node_by_id(leaf_id);
    assert(new_node && "New node not found in the new BDD.");

    leaf.next = new_node;
  }

  if (root) {
    root->visit_mutable_nodes([&new_bdd](EPNode *node) {
      Module *module = node->get_mutable_module();

      const BDDNode *node_bdd       = module->get_node();
      const bdd_node_id_t target_id = node_bdd->get_id();

      const BDDNode *new_node = new_bdd->get_node_by_id(target_id);
      assert(new_node && "BDDNode not found in the new BDD");

      module->set_node(new_node);

      return EPNodeVisitAction::Continue;
    });
  }

  meta.update_total_bdd_nodes(new_bdd.get());

  // Replacing the BDD might change the hit rate estimations.
  ctx.get_profiler().clear_cache();

  // Reset the BDD only here, because we might lose the final reference to it and we needed the old nodes to find the new ones.
  bdd = std::move(new_bdd);

  sort_leaves();
}

void EP::replace_bdd(std::unique_ptr<BDD> new_bdd, const translation_data_t &translation_data) {
  clear_caches();
  ctx.invalidate_loops();

  auto translate_next_node = [&translation_data](bdd_node_id_t node_id) {
    auto found_it = translation_data.next_nodes_translator.find(node_id);
    return (found_it != translation_data.next_nodes_translator.end()) ? found_it->second : node_id;
  };

  auto translate_processed_node = [&translation_data](bdd_node_id_t node_id) {
    auto found_it = translation_data.processed_nodes_translator.find(node_id);
    return (found_it != translation_data.processed_nodes_translator.end()) ? found_it->second : node_id;
  };

  for (EPLeaf &leaf : active_leaves) {
    assert(leaf.next && "Active leaf without a next node");

    bdd_node_id_t new_id    = translate_next_node(leaf.next->get_id());
    const BDDNode *new_node = new_bdd->get_node_by_id(new_id);
    assert(new_node && "New node not found in the new BDD.");

    leaf.next = new_node;
  }

  if (root) {
    root->visit_mutable_nodes([&new_bdd, translate_processed_node](EPNode *node) {
      Module *module = node->get_mutable_module();

      const BDDNode *node_bdd = module->get_node();
      bdd_node_id_t target_id = translate_processed_node(node_bdd->get_id());

      const BDDNode *new_node = new_bdd->get_node_by_id(target_id);
      assert(new_node && "BDDNode not found in the new BDD");

      module->set_node(new_node);

      return EPNodeVisitAction::Continue;
    });
  }

  meta.update_total_bdd_nodes(new_bdd.get());

  // Replacing the BDD might change the hit rate estimations.
  ctx.get_profiler().clear_cache();

  // Reset the BDD only here, because we might lose the final reference to it and we needed the old nodes to find the new ones.
  bdd = std::move(new_bdd);

  sort_leaves();
}

void EP::debug() const {
  cached_tput_speculation.reset();
  std::cerr << "\n";
  std::cerr << "ID: " << id << "\n";
  std::cerr << "Ancestors:";
  for (ep_id_t ancestor : ancestors) {
    std::cerr << "  " << ancestor;
  }
  std::cerr << "\n";
  debug_hit_rate();
  debug_placements();
  debug_active_leaves();
  debug_speculations();
  ctx.debug();
}

void EP::debug_placements() const {
  std::cerr << "Implementations:\n";
  const std::unordered_map<addr_t, DSImpl> &impls = ctx.get_ds_impls();
  for (const auto &[obj, impl] : impls) {
    std::cerr << "  " << obj << " -> " << impl << "\n";
  }
}

void EP::debug_hit_rate() const {
  const Profiler &profiler = ctx.get_profiler();
  profiler.debug();
}

void EP::debug_active_leaves() const {
  const Profiler &profiler = ctx.get_profiler();
  std::cerr << "Active leaves:\n";
  for (const EPLeaf &leaf : active_leaves) {
    assert(leaf.next && "Active leaf without a next node");
    std::cerr << "  " << leaf.next->dump(true, true);
    if (leaf.node) {
      std::cerr << " | " << leaf.node->dump();
      std::cerr << " | HR=" << profiler.get_hr(leaf.node) << "\n";
    }
  }
}

void EP::debug_speculations() const {
  if (!cached_speculations.has_value()) {
    speculate();
    assert(cached_speculations.has_value());
  }

  const pps_t ingress       = cached_speculations->ctx.get_perf_oracle().get_max_input_pps();
  const pps_t egress        = cached_speculations->ctx.get_perf_oracle().estimate_tput(ingress);
  const pps_t stable_egress = cached_speculations->ctx.get_perf_oracle().find_stable_tput(ingress);

  std::cerr << speculations2str(this, cached_speculations->speculations_per_node);
  std::cerr << "Speculative context:\n";
  cached_speculations->ctx.debug();

  const bps_t ingress_bps = pps2bps(ingress, ctx.get_profiler().get_avg_pkt_bytes());
  const bps_t egress_bps  = pps2bps(egress, ctx.get_profiler().get_avg_pkt_bytes());
  const bps_t stable_bps  = pps2bps(stable_egress, ctx.get_profiler().get_avg_pkt_bytes());

  std::cerr << "Ingress: " << ingress_bps << " (" << tput2str(ingress, "pps", true) << " | " << tput2str(ingress_bps, "bps", true) << ")\n";
  std::cerr << "Egress:  " << egress_bps << " (" << tput2str(egress, "pps", true) << " | " << tput2str(egress_bps, "bps", true) << ")\n";
  std::cerr << "Stable:  " << stable_bps << " (" << tput2str(stable_egress, "pps", true) << " | " << tput2str(stable_bps, "bps", true) << ")\n";

  std::cerr << "BDD profiled with speculative decisions:\n";
  ProfilerViz::visualize(bdd.get(), cached_speculations->ctx.get_profiler(), false);
}

void EP::assert_integrity() const {
  std::cerr << "***** Asserting integrity of EP " << id << " *****\n";
  std::vector<const EPNode *> nodes{root.get()};

  while (nodes.size()) {
    const EPNode *node = nodes.back();
    nodes.pop_back();

    assert_or_panic(node, "Null node");
    assert_or_panic(node->get_module(), "BDDNode without a module");

    const Module *module    = node->get_module();
    const BDDNode *bdd_node = module->get_node();
    assert_or_panic(bdd_node, "Module without a node");

    const BDDNode *found_bdd_node = bdd->get_node_by_id(bdd_node->get_id());
    assert_or_panic(bdd_node == found_bdd_node, "BDDNode not found in the BDD");

    for (const EPNode *child : node->get_children()) {
      assert_or_panic(child, "Null child");
      assert_or_panic(child->get_prev() == node, "Child (%s) without the correct parent (%s)", child->dump().c_str(), node->dump().c_str());
      nodes.push_back(child);
    }
  }

  for (const auto &[target, roots] : targets_roots) {
    for (const bdd_node_id_t root_id : roots) {
      const BDDNode *bdd_node = bdd->get_node_by_id(root_id);
      assert_or_panic(bdd_node, "Root node not found in the BDD");

      const BDDNode *found_bdd_node = bdd->get_node_by_id(bdd_node->get_id());
      assert_or_panic(bdd_node == found_bdd_node, "Root node not found in the BDD");
    }
  }

  for (const EPLeaf &leaf : active_leaves) {
    const BDDNode *next = leaf.next;
    assert_or_panic(next, "Active leaf without a next node");

    const BDDNode *found_next = bdd->get_node_by_id(next->get_id());
    assert_or_panic(next == found_next, "Next node not found in the BDD");
  }

  bdd->assert_inspection();

  // Force profiler to check its integrity against the BDD.
  ctx.get_profiler().get_hr_per_node(bdd.get());
}

hit_rate_t EP::get_active_leaf_hit_rate() const {
  const EPLeaf active_leaf = get_active_leaf();

  if (!active_leaf.node) {
    return 1_hr;
  }

  return ctx.get_profiler().get_hr(active_leaf.node);
}

port_ingress_t EP::get_active_leaf_node_egress() const {
  const EPLeaf active_leaf = get_active_leaf();
  const hit_rate_t hr      = get_active_leaf_hit_rate();

  port_ingress_t node_egress;
  if (!active_leaf.node) {
    node_egress.global = hr;
  } else {
    node_egress = get_node_egress(hr, active_leaf.node);
  }

  return node_egress;
}

void EP::sort_leaves() {
  TargetType initial_target = targets.get_initial_target().type;

  auto prioritize_switch_and_hot_paths = [this, initial_target](const EPLeaf &l1, const EPLeaf &l2) {
    // Only the first leaf may have no EPNode.
    assert(l1.node && "Leaf without a node");
    assert(l2.node && "Leaf without a node");

    if (l1.node->get_module()->get_next_target() != initial_target && l2.node->get_module()->get_next_target() == initial_target) {
      return false;
    }

    if (l1.node->get_module()->get_next_target() == initial_target && l2.node->get_module()->get_next_target() != initial_target) {
      return true;
    }

    if (l1.next == nullptr && l2.next == nullptr) {
      return true;
    }

    if (l1.next == nullptr && l2.next != nullptr) {
      return false;
    }

    if (l1.next != nullptr && l2.next == nullptr) {
      return true;
    }

    const hit_rate_t l1_hr = ctx.get_profiler().get_hr(l1.next);
    const hit_rate_t l2_hr = ctx.get_profiler().get_hr(l2.next);

    return l1_hr > l2_hr;
  };

  active_leaves.sort(prioritize_switch_and_hot_paths);
}

std::list<EP::speculation_target_t> EP::get_nodes_targeted_for_speculation() const {
  const steady_clock::time_point begin = steady_clock::now();
  std::list<speculation_target_t> speculation_targets;

  const TargetType initial_target = targets.get_initial_target().type;

  for (const EPLeaf &leaf : active_leaves) {
    const TargetType target = leaf.node ? leaf.node->get_module()->get_next_target() : initial_target;
    speculation_targets.emplace_back(leaf.next, target);
    for (const BDDNode *n : leaf.next->get_reachable_nodes()) {
      speculation_targets.emplace_back(n, target);
    }
  }

  // Breadth-first over the whole remaining BDD, whatever the leaves: the greedy speculation
  // packs stages in this order, and the estimate must not swing just because a branch got
  // implemented (which splits one leaf's interleaved subtrees into two sequential ones).
  // Depths in one traversal (the BDD's own lookup walks the tree per call).
  std::unordered_map<bdd_node_id_t, int> depth;
  std::function<void(const BDDNode *, int)> walk = [&](const BDDNode *n, int d) {
    while (n) {
      depth[n->get_id()] = d++;
      if (n->get_type() == BDDNodeType::Branch) {
        const LibBDD::Branch *branch = dynamic_cast<const LibBDD::Branch *>(n);
        walk(branch->get_on_true(), d);
        n = branch->get_on_false();
        continue;
      }
      n = n->get_next();
    }
  };
  walk(bdd->get_root(), 0);
  speculation_targets.sort(
      [&depth](const speculation_target_t &a, const speculation_target_t &b) { return depth.at(a.node->get_id()) < depth.at(b.node->get_id()); });

  GlobalStats::time_spec_targets += duration_cast<microseconds>(steady_clock::now() - begin).count();
  return speculation_targets;
}

EP::tput_cmp_t EP::compare_speculations_by_ignored_nodes(const speculations_t &speculations, const spec_impl_t &old_speculation,
                                                         const spec_impl_t &new_speculation, const speculation_target_t &speculation_target,
                                                         pps_t ingress, const std::list<speculation_target_t> &speculation_target_nodes) const {
  std::list<speculation_target_t> old_speculation_target_nodes;
  std::list<speculation_target_t> new_speculation_target_nodes;

  const bdd_node_ids_t old_future_nodes = filter_away_nodes(new_speculation.skip, old_speculation.skip);
  const TargetType old_next_target      = old_speculation.next_target.has_value() ? old_speculation.next_target.value() : speculation_target.target;
  for (const bdd_node_id_t old_future_node : old_future_nodes) {
    const BDDNode *old_node = bdd->get_node_by_id(old_future_node);
    if (old_node->get_type() == BDDNodeType::Route) {
      // Will be added.
      continue;
    }
    old_speculation_target_nodes.emplace_back(old_node, old_next_target);
  }

  const bdd_node_ids_t new_future_nodes = filter_away_nodes(old_speculation.skip, new_speculation.skip);
  const TargetType new_next_target      = new_speculation.next_target.has_value() ? new_speculation.next_target.value() : speculation_target.target;
  for (const bdd_node_id_t new_future_node : new_future_nodes) {
    const BDDNode *next_target_node = bdd->get_node_by_id(new_future_node);
    if (next_target_node->get_type() == BDDNodeType::Route) {
      // Will be added.
      continue;
    }
    new_speculation_target_nodes.emplace_back(next_target_node, new_next_target);
  }

  for (const speculation_target_t &t : speculation_target_nodes) {
    if (t.node->get_type() == BDDNodeType::Route) {
      old_speculation_target_nodes.emplace_back(t.node, old_speculation.next_target.has_value() ? old_speculation.next_target.value() : t.target);
      new_speculation_target_nodes.emplace_back(t.node, new_speculation.next_target.has_value() ? new_speculation.next_target.value() : t.target);
    }
  }

  // if (id == 1 && speculation_target.node->get_id() == 13) {
  //   std::cerr << "\n ||||||||||| Speculation comparison by ignored nodes |||||||||||\n";
  //   std::cerr << "Speculation target: " << speculation_target.node->dump(true, true) << " -> " << speculation_target.target << "\n";
  //   std::cerr << "Old speculation: " << spec2str(old_speculation, bdd.get()) << "\n";
  //   std::cerr << "Old speculation target nodes:\n";
  //   for (const speculation_target_t &t : old_speculation_target_nodes) {
  //     std::cerr << "  " << t.node->dump(true, true) << " -> " << t.target << "\n";
  //   }
  //   std::cerr << "New speculation: " << spec2str(new_speculation, bdd.get()) << "\n";
  //   std::cerr << "New speculation target nodes:\n";
  //   for (const speculation_target_t &t : new_speculation_target_nodes) {
  //     std::cerr << "  " << t.node->dump(true, true) << " -> " << t.target << "\n";
  //   }
  // }

  const speculations_t complete_speculation_peek_old =
      speculate(speculations.copy_and_append(old_speculation), old_speculation_target_nodes, ingress, SpeculationStrategy::OneShot);
  const speculations_t complete_speculation_peek_new =
      speculate(speculations.copy_and_append(new_speculation), new_speculation_target_nodes, ingress, SpeculationStrategy::OneShot);

  const pps_t old_pps = complete_speculation_peek_old.ctx.get_perf_oracle().find_stable_tput(ingress);
  const pps_t new_pps = complete_speculation_peek_new.ctx.get_perf_oracle().find_stable_tput(ingress);

  // if (id == 1 && speculation_target.node->get_id() == 13) {
  //   std::cerr << "old_pps estimated: " << complete_speculation_peek_old.ctx.get_perf_oracle().estimate_tput(ingress)
  //             << " (stable=" << complete_speculation_peek_old.ctx.get_perf_oracle().find_stable_tput(ingress) << ")\n";
  //   std::cerr << "new_pps estimated: " << complete_speculation_peek_new.ctx.get_perf_oracle().estimate_tput(ingress)
  //             << " (stable=" << complete_speculation_peek_new.ctx.get_perf_oracle().find_stable_tput(ingress) << ")\n";
  // }

  return {.old_pps = old_pps, .new_pps = new_pps};
}

EP::tput_cmp_t EP::compare_speculations_with_unexplored_nodes_lookahead(const speculations_t &speculations, const spec_impl_t &old_speculation,
                                                                        const spec_impl_t &new_speculation,
                                                                        const speculation_target_t &speculation_target, pps_t ingress,
                                                                        const std::list<speculation_target_t> &speculation_target_nodes) const {
  std::list<speculation_target_t> old_speculation_target_nodes;
  std::list<speculation_target_t> new_speculation_target_nodes;

  std::unordered_set<bdd_node_id_t> old_added_target_nodes;
  std::unordered_set<bdd_node_id_t> new_added_target_nodes;

  for (const BDDNode *reachable_node : speculation_target.node->get_reachable_nodes()) {
    old_speculation_target_nodes.emplace_back(reachable_node, old_speculation.next_target.has_value() ? old_speculation.next_target.value()
                                                                                                      : speculation_target.target);
    new_speculation_target_nodes.emplace_back(reachable_node, new_speculation.next_target.has_value() ? new_speculation.next_target.value()
                                                                                                      : speculation_target.target);

    old_added_target_nodes.insert(reachable_node->get_id());
    new_added_target_nodes.insert(reachable_node->get_id());
  }

  for (const speculation_target_t &t : speculation_target_nodes) {
    if (!old_added_target_nodes.contains(t.node->get_id())) {
      old_speculation_target_nodes.push_back(t);
    }

    if (!new_added_target_nodes.contains(t.node->get_id())) {
      new_speculation_target_nodes.push_back(t);
    }
  }

  old_speculation_target_nodes.remove_if(
      [&old_speculation](const speculation_target_t &t) { return old_speculation.skip.find(t.node->get_id()) != old_speculation.skip.end(); });

  new_speculation_target_nodes.remove_if(
      [&new_speculation](const speculation_target_t &t) { return new_speculation.skip.find(t.node->get_id()) != new_speculation.skip.end(); });

  const speculations_t complete_speculation_peek_old =
      speculate(speculations.copy_and_append(old_speculation), old_speculation_target_nodes, ingress, SpeculationStrategy::WithoutLookahead);
  const speculations_t complete_speculation_peek_new =
      speculate(speculations.copy_and_append(new_speculation), new_speculation_target_nodes, ingress, SpeculationStrategy::WithoutLookahead);

  const pps_t old_pps = complete_speculation_peek_old.ctx.get_perf_oracle().find_stable_tput(ingress);
  const pps_t new_pps = complete_speculation_peek_new.ctx.get_perf_oracle().find_stable_tput(ingress);

  // if (id == 1 && speculation_target.node->get_id() == 142) {
  //   std::cerr << "\n ||||||||||| Speculation comparison with unexplored nodes lookahead |||||||||||\n";
  //   std::cerr << "Considering nodes from " << speculation_target.node->dump(true, true) << ":\n";
  //   for (const BDDNode *reachable_node : speculation_target.node->get_reachable_nodes()) {
  //     std::cerr << "  " << reachable_node->dump(true, true) << "\n";
  //   }
  //   std::cerr << "Base:\n";
  //   std::cerr << speculations2str(this, speculations.speculations_per_node);
  //   speculations.ctx.get_perf_oracle().debug();
  //   std::cerr << "Old (" << spec2str(old_speculation, bdd.get()) << "):\n";
  //   std::cerr << speculations2str(this, complete_speculation_peek_old.speculations_per_node);
  //   complete_speculation_peek_old.ctx.get_perf_oracle().debug();
  //   std::cerr << "New (" << spec2str(new_speculation, bdd.get()) << "):\n";
  //   std::cerr << speculations2str(this, complete_speculation_peek_new.speculations_per_node);
  //   complete_speculation_peek_new.ctx.get_perf_oracle().debug();
  // }

  return {.old_pps = old_pps, .new_pps = new_pps};
}

// Compare the performance of an old speculation if it were subjected to the nodes ignored by the new speculation, and vise versa.
bool EP::is_better_speculation(const speculations_t &speculations, const spec_impl_t &old_speculation, const spec_impl_t &new_speculation,
                               const speculation_target_t &speculation_target, pps_t ingress,
                               const std::list<speculation_target_t> &speculation_target_nodes, SpeculationStrategy strategy) const {
  GlobalStats::num_phase1_speculations++;

  const steady_clock::time_point phase1_begin = steady_clock::now();
  tput_cmp_t tput_cmp =
      compare_speculations_by_ignored_nodes(speculations, old_speculation, new_speculation, speculation_target, ingress, speculation_target_nodes);
  GlobalStats::total_time_phase1 += duration_cast<microseconds>(steady_clock::now() - phase1_begin).count();

  // if (id == 1 && speculation_target.node->get_id() == 13) {
  //   std::cerr << "\n\n ************************* Speculation for " << speculation_target.node->dump(true, true) << "\n";
  //   std::cerr << "Speculation target: " << speculation_target.node->dump(true, true) << " -> " << speculation_target.target << "\n";
  //   std::cerr << "phase: 1\n";
  //   std::cerr << "id: " << id << "\n";
  //   std::cerr << "  old speculation:" << spec2str(old_speculation, bdd.get()) << "\n";
  //   std::cerr << "  new speculation:" << spec2str(new_speculation, bdd.get()) << "\n";
  //   std::cerr << "SpeculationStrategy? " << (strategy == SpeculationStrategy::WithLookahead ? "WithLookahead" : "WithoutLookahead") << "\n";
  //   std::cerr << "  is better than " << spec2str(old_speculation, bdd.get()) << "? " << (tput_cmp.new_pps > tput_cmp.old_pps) << "\n";
  //   std::cerr << "  old pps: " << tput_cmp.old_pps << "\n";
  //   std::cerr << "  new pps: " << tput_cmp.new_pps << "\n";
  // }

  if (tput_cmp.new_pps <= TPUT_PRECISION) {
    return false;
  }

  if (tput_cmp.old_pps <= TPUT_PRECISION) {
    return true;
  }

  if ((strategy == SpeculationStrategy::WithoutLookahead) || (std::llabs(tput_cmp.old_pps - tput_cmp.new_pps) > TPUT_PRECISION)) {
    return tput_cmp.new_pps > tput_cmp.old_pps;
  }

  // Two data-plane implementations of the same stateless step that tie (e.g. a rotate through
  // the hash unit or through shifts): keep the first, which the target lists first for a
  // reason (fewer stages), instead of a full-path lookahead per compute step.
  if (old_speculation.compute_step && new_speculation.compute_step && old_speculation.recirculated == new_speculation.recirculated) {
    return false;
  }

  // A node that (almost) never sees traffic can't change the throughput either way; a full-path
  // lookahead there would only rank the resources the cold path takes, at the cost of replaying
  // the rest of the plan twice per such node. Keep the first candidate (the target lists the
  // data-plane implementations first).
  if (speculations.ctx.get_profiler().get_hr(speculation_target.node) < COLD_NODE_HIT_RATE) {
    return false;
  }

  GlobalStats::num_phase2_speculations++;
  const steady_clock::time_point phase2_begin = steady_clock::now();
  tput_cmp = compare_speculations_with_unexplored_nodes_lookahead(speculations, old_speculation, new_speculation, speculation_target, ingress,
                                                                  speculation_target_nodes);
  GlobalStats::total_time_phase2 += duration_cast<microseconds>(steady_clock::now() - phase2_begin).count();

  // if (id == 1 && speculation_target.node->get_id() == 142) {
  //   std::cerr << "\n\n ************************* Speculation for " << speculation_target.node->dump(true, true) << "\n";
  //   std::cerr << "phase: 2\n";
  //   std::cerr << "id: " << id << "\n";
  //   std::cerr << "  " << spec2str(old_speculation, bdd.get()) << "\n";
  //   std::cerr << "  " << spec2str(new_speculation, bdd.get()) << "\n";
  //   std::cerr << "SpeculationStrategy? " << (strategy == SpeculationStrategy::WithLookahead ? "WithLookahead" : "WithoutLookahead") << "\n";
  //   std::cerr << "  is better than " << spec2str(old_speculation, bdd.get()) << "? " << (tput_cmp.new_pps > tput_cmp.old_pps) << "\n";
  //   std::cerr << "  old pps: " << tput_cmp.old_pps << "\n";
  //   std::cerr << "  new pps: " << tput_cmp.new_pps << "\n";
  // }

  if (std::llabs(tput_cmp.old_pps - tput_cmp.new_pps) > TPUT_PRECISION) {
    return tput_cmp.new_pps > tput_cmp.old_pps;
  }

  return false;
}

spec_impl_t EP::get_best_speculation(const speculation_target_t &speculation_target, const speculations_t &speculations, pps_t ingress,
                                     const std::list<speculation_target_t> &speculation_target_nodes, SpeculationStrategy strategy) const {
  std::optional<spec_impl_t> best;

  // The time the modules take to speculate: the whole loop but the comparisons, which speculate
  // further nodes themselves. Clocked once per node, not once per module tried: most modules
  // decline at once, and the clock reads cost the search a tenth of its time.
  const steady_clock::time_point modules_begin = steady_clock::now();
  steady_clock::duration comparing{0};

  // const bool dbg_condition = strategy == SpeculationStrategy::WithLookahead && (id == 1 && (speculation_target.node->get_id() == 13));

  // if (dbg_condition) {
  //   std::cerr << "\n~~~~~~~~~~~~~~~~~~~~ Getting best speculation for " << speculation_target.node->dump(true, true) << " ~~~~~~~~~~~~~~~~~~~~\n";
  //   std::cerr << speculations2str(this, speculations.speculations_per_node);
  // }

  for (const TargetView &target : targets.elements) {
    if (target.type != speculation_target.target) {
      continue;
    }

    // if (dbg_condition) {
    //   std::cerr << "Speculation target: " << speculation_target.node->dump(true, true) << " -> " << speculation_target.target << "\n";
    // }

    for (const ModuleFactory *modgen : target.module_factories) {
      // if (dbg_condition) {
      //   std::cerr << "Trying module " << modgen->get_name() << "...\n";
      // }

      std::optional<spec_impl_t> speculated;
      {
        const SpeculationScope speculating;
        speculated = modgen->speculate(this, speculation_target.node, speculations);
      }
      const std::optional<spec_impl_t> &spec = speculated;
      if (!spec.has_value()) {
        continue;
      }

      GlobalStats::num_speculated_modules++;

      // if (dbg_condition) {
      //   std::cerr << "  Candidate: " << spec2str(*spec, bdd.get()) << "\n";
      // }

      if (!best.has_value()) {
        best = std::move(speculated);
        // if (dbg_condition) {
        //   std::cerr << "\t* Set as best\n";
        // }
        continue;
      }

      if (strategy == SpeculationStrategy::OneShot && (!spec->next_target.has_value() || spec->next_target.value() == speculation_target.target)) {
        break;
      }

      assert(best.has_value() && "No best speculation");
      assert(spec.has_value() && "No speculation");

      // if (dbg_condition) {
      //   std::cerr << "\tis candidate better than " << spec2str(*best, bdd.get()) << "? ";
      //   std::cerr << "(strategy=";
      //   switch (strategy) {
      //   case SpeculationStrategy::OneShot:
      //     std::cerr << "OneShot";
      //     break;
      //   case SpeculationStrategy::WithoutLookahead:
      //     std::cerr << "WithoutLookahead";
      //     break;
      //   case SpeculationStrategy::WithLookahead:
      //     std::cerr << "WithLookahead";
      //     break;
      //   }
      //   std::cerr << ")\n";
      // }

      const steady_clock::time_point compare_begin = steady_clock::now();
      const bool is_better = is_better_speculation(speculations, *best, *spec, speculation_target, ingress, speculation_target_nodes, strategy);
      comparing += steady_clock::now() - compare_begin;

      if (is_better) {
        best = std::move(speculated);
      }

      // if (dbg_condition) {
      //   if (is_better) {
      //     std::cerr << " * Marked as best speculation: " << spec2str(*best, bdd.get()) << "\n";
      //   } else {
      //     std::cerr << "\tVeredict: " << spec2str(*spec, bdd.get()) << " is NOT candidate better than " << spec2str(*best, bdd.get()) << "\n";
      //   }
      // }
    }
  }

  GlobalStats::total_time_spent_speculating += duration_cast<microseconds>(steady_clock::now() - modules_begin - comparing).count();

  if (!best.has_value()) {
    speculations.ctx.debug();
    // EPViz::visualize(this, false);
    // BDDViz::visualize(bdd.get(), false);

    panic("No module to speculative execute\n"
          "EP:     %lu\n"
          "Target: %s\n"
          "Node:   %s",
          id, to_string(speculation_target.target).c_str(), speculation_target.node->dump(true).c_str());
  }

  // if (dbg_condition) {
  //   std::cerr << "Best: " << spec2str(*best, bdd.get()) << "\n";
  //   best->ctx.debug();
  //   dbg_pause();
  // }

  return std::move(*best);
}

speculations_t EP::speculate(const speculations_t &speculations, std::list<speculation_target_t> speculation_target_nodes, pps_t ingress,
                             SpeculationStrategy strategy) const {
  speculations_t complete_speculation = speculations;

  while (!speculation_target_nodes.empty()) {
    const speculation_target_t speculation_target = speculation_target_nodes.front();
    speculation_target_nodes.pop_front();

    // Simplification to speedup the speculation process.
    // We are only interested in the routing nodes if we are switching to the controller.
    if (speculation_target.target == TargetType::Controller && speculation_target.node->get_type() != BDDNodeType::Route) {
      continue;
    }

    const spec_impl_t speculation = get_best_speculation(speculation_target, complete_speculation, ingress, speculation_target_nodes, strategy);

    if (strategy == SpeculationStrategy::WithLookahead && speculation.next_target.has_value() &&
        speculation.next_target.value() == TargetType::Controller &&
        complete_speculation.ctx.get_profiler().get_hr(speculation_target.node) >= hit_rate_t(1e-3)) {
      GlobalStats::hot_nodes_speculated_to_controller[speculation_target.node->get_id()]++;
    }

    complete_speculation.append(speculation);

    if (speculation.next_target.has_value()) {
      std::unordered_set<const BDDNode *> affected_nodes;
      for (const BDDNode *n : speculation_target.node->get_reachable_nodes()) {
        affected_nodes.insert(n);
      }

      for (speculation_target_t &st : speculation_target_nodes) {
        if (affected_nodes.contains(st.node)) {
          st.target = speculation.next_target.value();
        }
      }
    }
    speculation_target_nodes.remove_if([&speculation](const speculation_target_t &st) {
      return speculation.skip.contains(st.node->get_id()) || (st.target == TargetType::Controller && st.node->get_type() != BDDNodeType::Route);
    });
  }

  return complete_speculation;
}

speculations_t EP::speculate(std::list<speculation_target_t> speculation_target_nodes, pps_t ingress, SpeculationStrategy strategy) const {
  speculations_t speculations = {
      .speculations_per_node = {},
      .ctx                   = ctx,
      .by_node               = {},
  };
  return speculate(speculations, speculation_target_nodes, ingress, strategy);
}

speculations_t EP::speculate() const {
  if (cached_speculations.has_value()) {
    return *cached_speculations;
  }

  const std::list<speculation_target_t> speculation_targets = get_nodes_targeted_for_speculation();
  const pps_t ingress                                       = estimate_tput_pps();
  const speculations_t complete_speculation                 = speculate(speculation_targets, ingress, SpeculationStrategy::WithLookahead);

  cached_speculations = complete_speculation;

  return complete_speculation;
}

const speculations_t &EP::get_speculations() const {
  if (!cached_speculations.has_value()) {
    speculate();
  }
  return cached_speculations.value();
}

pps_t EP::speculate_tput_pps() const {
  if (cached_tput_speculation.has_value()) {
    return *cached_tput_speculation;
  }

  const speculations_t complete_speculation = speculate();

  const pps_t ingress = complete_speculation.ctx.get_perf_oracle().get_max_input_pps();

  pps_t egress = complete_speculation.ctx.get_perf_oracle().find_stable_tput(ingress);

  // Round to the nearest precision to avoid tiny fluctuations.
  egress = (egress / TPUT_PRECISION) * TPUT_PRECISION;

  cached_tput_speculation = egress;

  return egress;
}

pps_t EP::estimate_tput_pps() const {
  if (cached_tput_estimation.has_value()) {
    return *cached_tput_estimation;
  }

  const pps_t max_ingress = ctx.get_perf_oracle().get_max_input_pps();
  const pps_t egress      = ctx.get_perf_oracle().find_stable_tput(max_ingress);
  cached_tput_estimation  = egress;

  return egress;
}

port_ingress_t EP::get_node_egress(hit_rate_t hr, const EPNode *node) const {
  port_ingress_t egress;
  if (node->get_module()->get_target() == TargetType::Controller) {
    egress.controller = hr;
    return egress;
  }

  const u8 past_recirculations = node->count_past_recirculations();

  if (past_recirculations == 0) {
    egress.global = hr;
  } else {
    egress.recirc[past_recirculations - 1] = hr;
  }

  return egress;
}

port_ingress_t EP::get_speculative_node_egress(hit_rate_t hr, const BDDNode *node, const speculations_t &speculations,
                                               bool local_recirculation_decision) const {
  port_ingress_t egress;

  u8 past_recirculations = local_recirculation_decision ? 1 : 0;

  const EPNode *leaf           = get_leaf_ep_node_from_bdd_node(node);
  const BDDNode *last_ancestor = nullptr;

  if (leaf && leaf->get_module()) {
    if (leaf->get_module()->get_target() == TargetType::Controller) {
      egress.controller = hr;
      return egress;
    } else {
      last_ancestor = leaf->get_module()->get_node();
      past_recirculations += leaf->count_past_recirculations();
    }
  }

  while (node && node != last_ancestor) {
    auto found_it = std::find_if(speculations.speculations_per_node.begin(), speculations.speculations_per_node.end(),
                                 [node](const spec_impl_lite_t &spec) { return spec.decision.node == node->get_id(); });
    if (found_it != speculations.speculations_per_node.end() && found_it->recirculated) {
      past_recirculations++;
    }

    node = node->get_prev();
  }

  if (past_recirculations == 0) {
    egress.global = hr;
  } else {
    egress.recirc[past_recirculations - 1] = hr;
  }

  return egress;
}

u8 EP::count_speculative_past_recirculations(const BDDNode *node, const speculations_t &speculations) const {
  u8 past_recirculations = 0;

  const EPNode *leaf           = get_leaf_ep_node_from_bdd_node(node);
  const BDDNode *last_ancestor = nullptr;
  if (leaf && leaf->get_module()) {
    last_ancestor = leaf->get_module()->get_node();
    past_recirculations += leaf->count_past_recirculations();
  }

  while (node && node != last_ancestor) {
    auto found_it = std::find_if(speculations.speculations_per_node.begin(), speculations.speculations_per_node.end(),
                                 [node](const spec_impl_lite_t &spec) { return spec.decision.node == node->get_id(); });
    if (found_it != speculations.speculations_per_node.end() && found_it->recirculated) {
      past_recirculations++;
    }
    node = node->get_prev();
  }

  return past_recirculations;
}

void EP::clear_caches() const {
  cached_speculations.reset();
  cached_tput_estimation.reset();
  cached_tput_speculation.reset();
}

const EPNode *EP::get_leaf_ep_node_from_bdd_node(const BDDNode *node) const {
  while (node) {
    for (const EPLeaf &leaf : active_leaves) {
      if (leaf.next == node) {
        return leaf.node;
      }
    }
    node = node->get_prev();
  }
  return nullptr;
}

} // namespace LibSynapse