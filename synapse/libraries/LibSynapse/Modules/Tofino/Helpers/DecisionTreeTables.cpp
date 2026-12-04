#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/ExecutionPlan.h>

#include <algorithm>
#include <map>
#include <set>
#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;
using LibCore::solver_toolbox;

namespace {

// Feature `index` of an array of 32-bit numbers that was traced byte by byte, as a number again.
// The bytes of a number computed by the NF are slices of that one value, which is then the feature;
// those of a narrower value that was widened are the value's own bytes under zeros.
klee::ref<klee::Expr> feature_value(klee::ref<klee::Expr> features, size_t index) {
  static std::unordered_map<std::string, klee::ref<klee::Expr>> known;
  const std::string id = std::to_string(features->hash()) + ":" + std::to_string(index);
  if (auto it = known.find(id); it != known.end()) {
    return it->second;
  }

  const bits_t width = DecisionTreeTables::FEATURE_BITS;
  // Built by KLEE itself, which folds a slice of a concatenation down to the pieces it covers.
  klee::ref<klee::Expr> raw = klee::ExtractExpr::create(features, index * width, width);

  klee::ref<klee::Expr> value;
  std::vector<klee::ref<klee::Expr>> bytes; // least significant first
  for (bits_t offset = 0; offset < width; offset += 8) {
    klee::ref<klee::Expr> byte = klee::ExtractExpr::create(features, index * width + offset, 8);
    bytes.push_back(byte);
    if (value.isNull() && byte->getKind() == klee::Expr::Extract && byte->getKid(0)->getWidth() == width &&
        solver_toolbox.are_exprs_always_equal(raw, byte->getKid(0))) {
      value = byte->getKid(0);
    }
  }

  if (value.isNull()) {
    while (!bytes.empty() && LibCore::is_constant(bytes.back()) && solver_toolbox.value_from_expr(bytes.back()) == 0) {
      bytes.pop_back();
    }
    if (bytes.empty()) {
      value = solver_toolbox.exprBuilder->Constant(0, width);
    } else {
      // The usual shape of a value read from memory: each byte ahead of the less significant ones.
      value = bytes.front();
      for (size_t i = 1; i < bytes.size(); i++) {
        value = klee::ConcatExpr::create(bytes[i], value);
      }
      if (value->getWidth() < width) {
        value = klee::ZExtExpr::create(value, width);
      }
    }
  }

  known[id] = value;
  return value;
}

// The objects the NF accessed before `node` on its path: the constant addresses its calls took.
std::set<addr_t> objects_accessed_before(const BDDNode *node) {
  std::set<addr_t> objs;
  for (const BDDNode *prev = node->get_prev(); prev; prev = prev->get_prev()) {
    if (prev->get_type() != BDDNodeType::Call) {
      continue;
    }
    for (const auto &[name, arg] : dynamic_cast<const Call *>(prev)->get_call().args) {
      if (!arg.expr.isNull() && arg.expr->getWidth() == 64 && LibCore::is_constant(arg.expr)) {
        objs.insert(solver_toolbox.value_from_expr(arg.expr));
      }
    }
  }
  return objs;
}

// The trees that share tables with tree `obj`, itself included, in a fixed order: those with as
// many features that the NF consults after accessing the same objects, at every prediction. A
// tree consulted after another on the same path has that other tree among the objects accessed
// before it, so two trees of a group never serve the same packet.
const std::vector<addr_t> &trees_sharing_tables(const EP *ep, addr_t obj) {
  static std::unordered_map<addr_t, std::vector<addr_t>> known;
  if (auto it = known.find(obj); it != known.end()) {
    return it->second;
  }

  using where_t = std::set<std::set<addr_t>>;
  std::map<addr_t, where_t> where;
  for (const Call *predict : ep->get_bdd()->get_root()->get_future_functions({"decision_tree_predict"})) {
    const addr_t tree = expr_addr_to_obj_addr(predict->get_call().args.at("tree").expr);
    where[tree].insert(objects_accessed_before(predict));
  }

  const size_t num_features = ep->get_ctx().get_decision_tree_config(obj).max_bins.size();
  std::vector<addr_t> group;
  for (const auto &[tree, tree_where] : where) {
    if (tree_where == where.at(obj) && ep->get_ctx().get_decision_tree_config(tree).max_bins.size() == num_features) {
      group.push_back(tree);
    }
  }
  assert(group.size() <= (1u << DecisionTreeTables::TREE_BITS) && "More trees than tree numbers");

  for (addr_t tree : group) {
    known[tree] = group;
  }
  return known.at(obj);
}

// The widest each feature gets, over every prediction the NF makes with any of the trees. The
// tables are shared by all of them, so they are sized for all of them.
std::vector<bits_t> features_value_bits(const EP *ep, const std::vector<addr_t> &group, size_t num_features) {
  std::vector<bits_t> widest(num_features, 1);

  for (const Call *predict : ep->get_bdd()->get_root()->get_future_functions({"decision_tree_predict"})) {
    const decision_tree_data_t other = TofinoModuleFactory::get_decision_tree_data(ep->get_ctx(), predict);
    if (std::find(group.begin(), group.end(), other.obj) == group.end()) {
      continue;
    }
    for (size_t i = 0; i < other.features.size(); i++) {
      widest[i] = std::max(widest[i], LibCore::max_value_bits(other.features[i]));
    }
  }

  return widest;
}

bool can_place(const EP *ep, const BDDNode *node, const DS *ds, const std::optional<std::unordered_set<DS_ID>> &deps) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  return deps ? tofino_ctx->can_place(ep, node, ds, *deps) : tofino_ctx->can_place(ep, node, ds);
}

DecisionTreeTables *build_decision_tree_tables(const EP *ep, const BDDNode *node, const decision_tree_data_t &data,
                                               const std::optional<std::unordered_set<DS_ID>> &deps) {
  const std::vector<addr_t> &group = trees_sharing_tables(ep, data.obj);

  std::vector<DecisionTreeTables::tree_t> trees;
  for (addr_t tree : group) {
    const decision_tree_config_t &cfg = ep->get_ctx().get_decision_tree_config(tree);
    std::optional<u32> nodes;
    if (cfg.nodes) {
      nodes = static_cast<u32>(*cfg.nodes);
    }
    trees.push_back({tree, static_cast<u32>(cfg.capacity), cfg.max_bins, nodes, cfg.thresholds});
  }

  if (DecisionTreeTables::key_bits(trees) == DecisionTreeTables::TREE_BITS ||
      DecisionTreeTables::key_bits(trees) > DecisionTreeTables::MAX_CODES_BITS) {
    return nullptr;
  }

  const DS_ID id = "decision_trees_" + std::to_string(group.front());

  DecisionTreeTables *tables = new DecisionTreeTables(id, trees, features_value_bits(ep, group, data.max_bins.size()));

  if (!can_place(ep, node, tables, deps)) {
    delete tables;
    tables = nullptr;
  }

  return tables;
}

bool has_decision_tree_tables(const EP *ep, const decision_tree_data_t &data) {
  return ep->get_ctx().get_target_ctx<TofinoContext>()->get_data_structures().has(data.obj);
}

DecisionTreeTables *get_decision_tree_tables(const EP *ep, const decision_tree_data_t &data) {
  const TofinoContext *tofino_ctx    = ep->get_ctx().get_target_ctx<TofinoContext>();
  const std::unordered_set<DS *> &ds = tofino_ctx->get_data_structures().get_ds(data.obj);
  assert(ds.size() == 1 && "Expected exactly one DS");
  assert((*ds.begin())->type == DSType::DecisionTreeTables && "Unexpected type");
  return dynamic_cast<DecisionTreeTables *>(*ds.begin());
}

} // namespace

std::unordered_set<bdd_node_id_t> TofinoModuleFactory::get_ifs_skipped_by_prediction(const EP *ep, const BDDNode *node,
                                                                                     const decision_tree_data_t &data,
                                                                                     const speculations_t *speculations, const EPNode *from) {
  const std::vector<addr_t> &group = trees_sharing_tables(ep, data.obj);
  const auto same_tables           = [&ep, &group](const BDDNode *other_arm) {
    for (const Call *predict : other_arm->get_future_functions({"decision_tree_predict"})) {
      const addr_t tree = expr_addr_to_obj_addr(predict->get_call().args.at("tree").expr);
      if (std::find(group.begin(), group.end(), tree) != group.end()) {
        return true;
      }
    }
    return false;
  };
  return TofinoContext::get_ifs_skipped_by_lookup(ep, node, data.features, same_tables, speculations, from);
}

decision_tree_data_t TofinoModuleFactory::get_decision_tree_data(const Context &ctx, const Call *decision_tree_predict) {
  const call_t &call = decision_tree_predict->get_call();
  assert(call.function_name == "decision_tree_predict" && "Unexpected function");

  const addr_t obj                  = expr_addr_to_obj_addr(call.args.at("tree").expr);
  const decision_tree_config_t &cfg = ctx.get_decision_tree_config(obj);

  // The features are an array of 32-bit numbers in memory, the first one in the lowest bits.
  klee::ref<klee::Expr> features = call.args.at("features").in;
  assert_or_panic(features->getWidth() == cfg.max_bins.size() * DecisionTreeTables::FEATURE_BITS,
                  "Decision tree %lu: predicting from %u bits of features, the tree has %lu features", obj, features->getWidth(),
                  cfg.max_bins.size());

  decision_tree_data_t data;
  data.obj        = obj;
  data.capacity   = static_cast<u32>(cfg.capacity);
  data.max_bins   = cfg.max_bins;
  data.prediction = call.ret;
  for (size_t i = 0; i < cfg.max_bins.size(); i++) {
    data.features.push_back(feature_value(features, i));
  }

  return data;
}

DecisionTreeTables *TofinoModuleFactory::build_or_reuse_decision_tree_tables(const EP *ep, const BDDNode *node, const decision_tree_data_t &data,
                                                                             const std::optional<std::unordered_set<DS_ID>> &deps) {
  // Another tree of the group may have brought the tables already.
  if (!has_decision_tree_tables(ep, data)) {
    return build_decision_tree_tables(ep, node, data, deps);
  }

  DecisionTreeTables *tables = get_decision_tree_tables(ep, data);
  return can_place(ep, node, tables, deps) ? tables : nullptr;
}

bool TofinoModuleFactory::can_build_or_reuse_decision_tree_tables(const EP *ep, const BDDNode *node, const decision_tree_data_t &data,
                                                                  const std::optional<std::unordered_set<DS_ID>> &deps) {
  if (has_decision_tree_tables(ep, data)) {
    return can_place(ep, node, get_decision_tree_tables(ep, data), deps);
  }

  DecisionTreeTables *tables = build_decision_tree_tables(ep, node, data, deps);
  if (!tables) {
    return false;
  }

  delete tables;
  return true;
}

} // namespace Tofino
} // namespace LibSynapse
