#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

namespace LibSynapse {
namespace Tofino {

class VectorRegisterLookup : public TofinoModule {
public:
  // A cell the program only compares, `time - cell < bound`: the register's stateful ALU compares
  // it and hands back `flag`, 1 when it holds (tofino/experiments/salu-compare), at no stage of
  // its own; the comparison read past the lookup is `flag == 1` (the factory rewrites the BDD).
  struct compared_t {
    klee::ref<klee::Expr> time;
    u64 bound;
    klee::ref<klee::Expr> flag;
  };

private:
  DS_ID id;
  addr_t obj;
  klee::ref<klee::Expr> index;
  klee::ref<klee::Expr> value;
  std::optional<compared_t> compared;

public:
  VectorRegisterLookup(const BDDNode *_node, DS_ID _id, addr_t _obj, klee::ref<klee::Expr> _index, klee::ref<klee::Expr> _value,
                       std::optional<compared_t> _compared = {})
      : TofinoModule(ModuleType::Tofino_VectorRegisterLookup, "VectorRegisterLookup", _node), id(_id), obj(_obj), index(_index), value(_value),
        compared(_compared) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new VectorRegisterLookup(node, id, obj, index, value, compared);
    return cloned;
  }

  const std::optional<compared_t> &get_compared() const { return compared; }

  DS_ID get_id() const { return id; }
  addr_t get_obj() const { return obj; }
  klee::ref<klee::Expr> get_index() const { return index; }
  klee::ref<klee::Expr> get_value() const { return value; }

  virtual std::unordered_set<DS_ID> get_generated_ds() const override { return {id}; }
};

class VectorRegisterLookupFactory : public TofinoModuleFactory {
public:
  VectorRegisterLookupFactory() : TofinoModuleFactory(ModuleType::Tofino_VectorRegisterLookup, "VectorRegisterLookup") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse