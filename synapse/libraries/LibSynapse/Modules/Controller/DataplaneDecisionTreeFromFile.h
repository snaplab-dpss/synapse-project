#pragma once

#include <LibSynapse/Modules/Controller/ControllerModule.h>

namespace LibSynapse {
namespace Controller {

class DataplaneDecisionTreeFromFile : public ControllerModule {
private:
  addr_t obj;
  klee::ref<klee::Expr> fname;

public:
  DataplaneDecisionTreeFromFile(const BDDNode *_node, addr_t _obj, klee::ref<klee::Expr> _fname)
      : ControllerModule(ModuleType::Controller_DataplaneDecisionTreeFromFile, "DataplaneDecisionTreeFromFile", _node), obj(_obj), fname(_fname) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new DataplaneDecisionTreeFromFile(node, obj, fname);
    return cloned;
  }

  addr_t get_obj() const { return obj; }
  klee::ref<klee::Expr> get_fname() const { return fname; }
};

class DataplaneDecisionTreeFromFileFactory : public ControllerModuleFactory {
public:
  DataplaneDecisionTreeFromFileFactory()
      : ControllerModuleFactory(ModuleType::Controller_DataplaneDecisionTreeFromFile, "DataplaneDecisionTreeFromFile") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Controller
} // namespace LibSynapse
