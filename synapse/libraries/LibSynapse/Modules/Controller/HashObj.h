#pragma once

#include <LibSynapse/Modules/Controller/ControllerModule.h>

namespace LibSynapse {
namespace Controller {

class HashObj : public ControllerModule {
private:
  addr_t obj_addr;
  klee::ref<klee::Expr> in;
  klee::ref<klee::Expr> hash;
  std::vector<LibBDD::symmetric_pair_t> symmetric_pairs; // hash_obj_symmetric's; none for hash_obj.

public:
  HashObj(const BDDNode *_node, addr_t _obj_addr, klee::ref<klee::Expr> _in, klee::ref<klee::Expr> _hash,
          const std::vector<LibBDD::symmetric_pair_t> &_symmetric_pairs)
      : ControllerModule(ModuleType::Controller_HashObj, "HashObj", _node), obj_addr(_obj_addr), in(_in), hash(_hash),
        symmetric_pairs(_symmetric_pairs) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new HashObj(node, obj_addr, in, hash, symmetric_pairs);
    return cloned;
  }

  addr_t get_obj_addr() const { return obj_addr; }
  klee::ref<klee::Expr> get_in() const { return in; }
  klee::ref<klee::Expr> get_hash() const { return hash; }
  const std::vector<LibBDD::symmetric_pair_t> &get_symmetric_pairs() const { return symmetric_pairs; }
};

class HashObjFactory : public ControllerModuleFactory {
public:
  HashObjFactory() : ControllerModuleFactory(ModuleType::Controller_HashObj, "HashObj") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Controller
} // namespace LibSynapse
