#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

#include <array>
#include <optional>
#include <vector>

namespace LibSynapse {
namespace Tofino {

// A vector cell that is read, tested, and written one way or the other depending on the test, in
// one register action:
//
//   out = value; if (condition) value = write_on_true; else value = write_on_false;
//
// The condition may test the cell's own value, a value computed before the register, or one of
// each: a stateful ALU evaluates two conditions. The cell's old value comes out, so the branch
// itself stays in the plan as an ordinary gateway and both its sides can go on using it.
//
// A cell of two equal fields can spend the two conditions on one field each instead: it is then
// one paired register entry, written whole on one side of the condition and left alone on the
// other, and each test comes out as a flag of its own, for whatever reads it again
// (tofino/experiments/paired-owner-time).
class VectorRegisterConditionalUpdate : public TofinoModule {
public:
  struct pair_t {
    struct test_t {
      klee::ref<klee::Expr> expr;    // as the program writes it
      klee::ref<klee::Expr> field;   // the field it reads, as written in `expr`
      klee::ref<klee::Expr> operand; // what it compares the field with, unless a constant
      bool high;                     // the field: the cell's high half, or its low one
      klee::ref<klee::Expr> flag;    // 1 when the test holds
    };

    std::array<test_t, 2> tests;
    // What the register takes as inputs, set ahead of it.
    std::vector<klee::ref<klee::Expr>> operands;
    // Low and high field of the entry on the writing side: one of `operands`, or a constant.
    std::array<klee::ref<klee::Expr>, 2> written;
    bool written_if_condition_holds;
    bool cell_read_beyond_tests;
  };

private:
  DS_ID id;
  addr_t obj;
  klee::ref<klee::Expr> index;
  klee::ref<klee::Expr> read_value;
  klee::ref<klee::Expr> condition;
  klee::ref<klee::Expr> write_on_true;
  klee::ref<klee::Expr> write_on_false;
  std::optional<pair_t> pair;

public:
  VectorRegisterConditionalUpdate(const BDDNode *_node, DS_ID _id, addr_t _obj, klee::ref<klee::Expr> _index, klee::ref<klee::Expr> _read_value,
                                  klee::ref<klee::Expr> _condition, klee::ref<klee::Expr> _write_on_true, klee::ref<klee::Expr> _write_on_false,
                                  const std::optional<pair_t> &_pair = {})
      : TofinoModule(ModuleType::Tofino_VectorRegisterConditionalUpdate, "VectorRegisterConditionalUpdate", _node), id(_id), obj(_obj), index(_index),
        read_value(_read_value), condition(_condition), write_on_true(_write_on_true), write_on_false(_write_on_false), pair(_pair) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override {
    return new VectorRegisterConditionalUpdate(node, id, obj, index, read_value, condition, write_on_true, write_on_false, pair);
  }

  DS_ID get_id() const { return id; }
  addr_t get_obj() const { return obj; }
  klee::ref<klee::Expr> get_index() const { return index; }
  klee::ref<klee::Expr> get_read_value() const { return read_value; }
  klee::ref<klee::Expr> get_condition() const { return condition; }
  klee::ref<klee::Expr> get_write_on_true() const { return write_on_true; }
  klee::ref<klee::Expr> get_write_on_false() const { return write_on_false; }
  const std::optional<pair_t> &get_pair() const { return pair; }

  static DS_ID build_decode_step_id(const BDDNode *node) { return "decode_" + std::to_string(node->get_id()); }

  virtual std::unordered_set<DS_ID> get_generated_ds() const override {
    return pair ? std::unordered_set<DS_ID>{id, build_decode_step_id(node)} : std::unordered_set<DS_ID>{id};
  }
};

class VectorRegisterConditionalUpdateFactory : public TofinoModuleFactory {
public:
  VectorRegisterConditionalUpdateFactory()
      : TofinoModuleFactory(ModuleType::Tofino_VectorRegisterConditionalUpdate, "VectorRegisterConditionalUpdate") {}

  static bool matches_pattern(const EP *ep, const BDDNode *node);

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse
