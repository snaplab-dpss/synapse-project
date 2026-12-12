#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterLookup.h>

namespace LibSynapse {
namespace Tofino {

// A cell the program compares with a time (`time - cell < bound`) and then overwrites with that
// time, e.g. a last-seen timestamp refreshed on every packet: one register action compares the
// cell as it was, hands back the flag (and the cell), and stores the time
// (tofino/experiments/salu-compare, variants 4 and 5). The cell's returns leave the BDD.
class VectorRegisterTestAndUpdate : public TofinoModule {
private:
  DS_ID id;
  addr_t obj;
  klee::ref<klee::Expr> index;
  klee::ref<klee::Expr> value;
  VectorRegisterLookup::compared_t compared;

public:
  VectorRegisterTestAndUpdate(const BDDNode *_node, DS_ID _id, addr_t _obj, klee::ref<klee::Expr> _index, klee::ref<klee::Expr> _value,
                              const VectorRegisterLookup::compared_t &_compared)
      : TofinoModule(ModuleType::Tofino_VectorRegisterTestAndUpdate, "VectorRegisterTestAndUpdate", _node), id(_id), obj(_obj), index(_index),
        value(_value), compared(_compared) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new VectorRegisterTestAndUpdate(node, id, obj, index, value, compared);
    return cloned;
  }

  DS_ID get_id() const { return id; }
  addr_t get_obj() const { return obj; }
  klee::ref<klee::Expr> get_index() const { return index; }
  klee::ref<klee::Expr> get_value() const { return value; }
  const VectorRegisterLookup::compared_t &get_compared() const { return compared; }

  virtual std::unordered_set<DS_ID> get_generated_ds() const override { return {id}; }
};

class VectorRegisterTestAndUpdateFactory : public TofinoModuleFactory {
public:
  VectorRegisterTestAndUpdateFactory() : TofinoModuleFactory(ModuleType::Tofino_VectorRegisterTestAndUpdate, "VectorRegisterTestAndUpdate") {}

  static bool matches_pattern(const EP *ep, const BDDNode *node);

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse
