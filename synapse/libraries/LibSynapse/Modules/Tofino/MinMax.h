#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

namespace LibSynapse {
namespace Tofino {

// The NF's min(a, b) or max(a, b) of two values the data plane holds: one action that compares,
// after one that loads the operands when they are not plain fields as they stand (packet bytes
// read as a number, or values narrower than their type), and before one that widens the result
// when the comparison was made at the values' own width.
class MinMax : public TofinoModule {
private:
  bool is_min;
  klee::ref<klee::Expr> a;
  klee::ref<klee::Expr> b;
  klee::ref<klee::Expr> out;
  std::vector<DS_ID> actions; // in the order they run

public:
  MinMax(const BDDNode *_node, bool _is_min, klee::ref<klee::Expr> _a, klee::ref<klee::Expr> _b, klee::ref<klee::Expr> _out,
         const std::vector<DS_ID> &_actions)
      : TofinoModule(ModuleType::Tofino_MinMax, "MinMax", _node), is_min(_is_min), a(_a), b(_b), out(_out), actions(_actions) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const override { return new MinMax(node, is_min, a, b, out, actions); }

  bool get_is_min() const { return is_min; }
  klee::ref<klee::Expr> get_a() const { return a; }
  klee::ref<klee::Expr> get_b() const { return b; }
  klee::ref<klee::Expr> get_out() const { return out; }

  virtual std::unordered_set<DS_ID> get_generated_ds() const override { return {actions.begin(), actions.end()}; }

  // The width the comparison is made at: the values' own when that is 8 or 16 bits, so that
  // bf-p4c can allocate it (tofino/experiments/min-max), else the result's.
  static bits_t comparison_bits(klee::ref<klee::Expr> a, klee::ref<klee::Expr> b, klee::ref<klee::Expr> out);
};

class MinMaxFactory : public TofinoModuleFactory {
public:
  MinMaxFactory() : TofinoModuleFactory(ModuleType::Tofino_MinMax, "MinMax") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;
};

} // namespace Tofino
} // namespace LibSynapse
