#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

namespace LibSynapse {
namespace Tofino {

// A borrow and its return as one register action that changes the cell and hands a value back:
// cell + operand or a plain write, which return the cell as it was, and min/max(cell, operand),
// which return the new cell as the result of the min/max call the NF made.
class VectorRegisterModify : public TofinoModule {
private:
  DS_ID id;
  addr_t obj;
  klee::ref<klee::Expr> index;
  klee::ref<klee::Expr> cell; // as the borrow read it
  RegisterModificationKind kind;
  klee::ref<klee::Expr> operand;
  klee::ref<klee::Expr> absorbed_result; // of the min/max call, for Min and Max

public:
  VectorRegisterModify(const BDDNode *_node, DS_ID _id, addr_t _obj, klee::ref<klee::Expr> _index, klee::ref<klee::Expr> _cell,
                       RegisterModificationKind _kind, klee::ref<klee::Expr> _operand, klee::ref<klee::Expr> _absorbed_result)
      : TofinoModule(ModuleType::Tofino_VectorRegisterModify, "VectorRegisterModify", _node), id(_id), obj(_obj), index(_index), cell(_cell),
        kind(_kind), operand(_operand), absorbed_result(_absorbed_result) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    Module *cloned = new VectorRegisterModify(node, id, obj, index, cell, kind, operand, absorbed_result);
    return cloned;
  }

  DS_ID get_id() const { return id; }
  addr_t get_obj() const { return obj; }
  klee::ref<klee::Expr> get_index() const { return index; }
  klee::ref<klee::Expr> get_cell() const { return cell; }
  RegisterModificationKind get_kind() const { return kind; }
  klee::ref<klee::Expr> get_operand() const { return operand; }
  klee::ref<klee::Expr> get_absorbed_result() const { return absorbed_result; }

  static RegisterActionType action_of(RegisterModificationKind kind);

  virtual std::unordered_set<DS_ID> get_generated_ds() const override { return {id}; }
};

class VectorRegisterModifyFactory : public TofinoModuleFactory {
public:
  VectorRegisterModifyFactory() : TofinoModuleFactory(ModuleType::Tofino_VectorRegisterModify, "VectorRegisterModify") {}

  // Whether this module, not the plain update, implements the return: the plain update cannot
  // (`plain_update_fits` says whether it could write the value), or it could but would not hand
  // back what later nodes read.
  static bool takes(const TNA &tna, const LibBDD::Call *vector_return, bool plain_update_fits);

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse
