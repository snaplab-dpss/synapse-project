#pragma once

#include <LibSynapse/Modules/Controller/ControllerModule.h>

namespace LibSynapse {
namespace Controller {

class DataplaneDecisionTreePredict : public ControllerModule {
private:
  addr_t obj;
  klee::ref<klee::Expr> features;
  klee::ref<klee::Expr> prediction;

public:
  DataplaneDecisionTreePredict(const BDDNode *_node, addr_t _obj, klee::ref<klee::Expr> _features, klee::ref<klee::Expr> _prediction)
      : ControllerModule(ModuleType::Controller_DataplaneDecisionTreePredict, "DataplaneDecisionTreePredict", _node), obj(_obj), features(_features),
        prediction(_prediction) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new DataplaneDecisionTreePredict(node, obj, features, prediction);
    return cloned;
  }

  addr_t get_obj() const { return obj; }
  klee::ref<klee::Expr> get_features() const { return features; }
  klee::ref<klee::Expr> get_prediction() const { return prediction; }
};

class DataplaneDecisionTreePredictFactory : public ControllerModuleFactory {
public:
  DataplaneDecisionTreePredictFactory()
      : ControllerModuleFactory(ModuleType::Controller_DataplaneDecisionTreePredict, "DataplaneDecisionTreePredict") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Controller
} // namespace LibSynapse
