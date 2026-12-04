#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

namespace LibSynapse {
namespace Tofino {

// A prediction from a decision tree held in match tables: each feature's value is turned into its
// code, and the codes together are matched to the leaf's value.
class DecisionTreePredict : public TofinoModule {
private:
  DS_ID id;
  addr_t obj;
  std::vector<klee::ref<klee::Expr>> features;
  klee::ref<klee::Expr> prediction;
  DS_ID load_action; // Where the tree's number and the features' values are loaded into the tables' keys.

public:
  DecisionTreePredict(const BDDNode *_node, DS_ID _id, addr_t _obj, const std::vector<klee::ref<klee::Expr>> &_features,
                      klee::ref<klee::Expr> _prediction, const DS_ID &_load_action)
      : TofinoModule(ModuleType::Tofino_DecisionTreePredict, "DecisionTreePredict", _node), id(_id), obj(_obj), features(_features),
        prediction(_prediction), load_action(_load_action) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new DecisionTreePredict(node, id, obj, features, prediction, load_action);
    return cloned;
  }

  DS_ID get_id() const { return id; }
  addr_t get_obj() const { return obj; }
  const std::vector<klee::ref<klee::Expr>> &get_features() const { return features; }
  klee::ref<klee::Expr> get_prediction() const { return prediction; }

  const DS_ID &get_load_action() const { return load_action; }

  virtual std::unordered_set<DS_ID> get_generated_ds() const override { return {id, load_action}; }
};

class DecisionTreePredictFactory : public TofinoModuleFactory {
public:
  DecisionTreePredictFactory() : TofinoModuleFactory(ModuleType::Tofino_DecisionTreePredict, "DecisionTreePredict") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse
