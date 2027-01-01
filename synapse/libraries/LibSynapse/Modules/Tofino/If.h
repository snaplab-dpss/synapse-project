#pragma once

#include <LibSynapse/Modules/Tofino/TofinoModule.h>

namespace LibSynapse {
namespace Tofino {

class If : public TofinoModule {
public:
  enum class ConditionActionHelper {
    None,
    CheckSignBitForLessThan32b,
    CheckSignBitForLessThanOrEqual32b,
    CheckSignBitForGreaterThan32b,
    CheckSignBitForGreaterThanOrEqual32b,
    // Unsigned 32-bit `a < b` / `a <= b`: the difference's sign bit decides only when both
    // operands lie in the same half of the range, so the gateway also reads their top bits.
    CheckTopBitsForUnsignedLessThan32b,
    CheckTopBitsForUnsignedLessThanOrEqual32b,
  };

  struct phv_limitation_workaround_t {
    If::ConditionActionHelper action_helper;
    klee::ref<klee::Expr> lhs;
    klee::ref<klee::Expr> rhs;

    phv_limitation_workaround_t() : action_helper(If::ConditionActionHelper::None), lhs(nullptr), rhs(nullptr) {}
    phv_limitation_workaround_t(If::ConditionActionHelper _action_helper, klee::ref<klee::Expr> _lhs, klee::ref<klee::Expr> _rhs)
        : action_helper(_action_helper), lhs(_lhs), rhs(_rhs) {}
  };

  struct condition_t {
    klee::ref<klee::Expr> expr;
    phv_limitation_workaround_t phv_limitation_workaround;
    // Arithmetic operands of the condition that a gateway can't evaluate inline (e.g.
    // `count + 1` in `(count + 1) <= 63`). The synthesizer materializes each into a
    // metadata field in a preceding action; the gateway then compares that field.
    std::vector<klee::ref<klee::Expr>> operands_to_materialize;

    condition_t(klee::ref<klee::Expr> _expr) : expr(_expr), phv_limitation_workaround() {}
    condition_t(klee::ref<klee::Expr> _expr, phv_limitation_workaround_t _phv_limitation_workaround)
        : expr(_expr), phv_limitation_workaround(_phv_limitation_workaround) {}
  };

  // An arithmetic operand of the condition, computed in the data plane ahead of the gateway
  // as op `op_id` of the ComputeAction `action_id` (a gateway can't evaluate arithmetic, and
  // a bare assignment in the apply block gets folded back into the condition by bf-p4c).
  using materialized_operand_t = TofinoModuleFactory::compute_operand_t;

private:
  klee::ref<klee::Expr> original_condition;

  // AND-changed conditions.
  // Every condition must be met to be equivalent to the original condition.
  // This will later be split into multiple branch conditions, each evaluating
  // each sub condition.
  std::vector<condition_t> conditions;
  std::vector<materialized_operand_t> materialized_operands;
  // A condition with ORs is several alternatives, each a run of `conditions` that must all be
  // met; it holds when any alternative does. These are the runs' lengths, in order; empty when
  // there is a single alternative, which is all of `conditions`.
  std::vector<size_t> alternatives;
  // The actions of the comparisons a gateway cannot make (phv_limitation_workaround_t): the
  // subtraction whose sign the gateway reads, after the computation of an operand that is not a
  // field yet. They run ahead of the gateway, like the materialized operands.
  std::vector<DS_ID> comparison_actions;
  std::optional<DS_ID> stored_flag;

public:
  If(const BDDNode *_node, klee::ref<klee::Expr> _original_condition, const std::vector<condition_t> &_conditions,
     const std::vector<materialized_operand_t> &_materialized_operands = {}, const std::vector<size_t> &_alternatives = {},
     const std::vector<DS_ID> &_comparison_actions = {}, const std::optional<DS_ID> &_stored_flag = {})
      : TofinoModule(ModuleType::Tofino_If, "If", _node), original_condition(_original_condition), conditions(_conditions),
        materialized_operands(_materialized_operands), alternatives(_alternatives), comparison_actions(_comparison_actions),
        stored_flag(_stored_flag) {}

  If(const BDDNode *_node, klee::ref<klee::Expr> _original_condition)
      : TofinoModule(ModuleType::Tofino_If, "If", _node), original_condition(_original_condition), conditions({_original_condition}) {}

  virtual EPVisitor::Action visit(EPVisitor &visitor, const EP *ep, const EPNode *ep_node) const override { return visitor.visit(ep, ep_node, this); }

  virtual Module *clone() const {
    If *cloned = new If(node, original_condition, conditions, materialized_operands, alternatives, comparison_actions, stored_flag);
    return cloned;
  }

  klee::ref<klee::Expr> get_original_condition() const { return original_condition; }
  const std::vector<condition_t> &get_conditions() const { return conditions; }
  const std::vector<size_t> &get_alternatives() const { return alternatives; }
  const std::vector<materialized_operand_t> &get_materialized_operands() const { return materialized_operands; }
  bool stores_flag() const { return stored_flag.has_value(); }

  virtual std::unordered_set<DS_ID> get_generated_ds() const override {
    std::unordered_set<DS_ID> ids;
    for (const materialized_operand_t &operand : materialized_operands) {
      ids.insert(operand.action_id);
    }
    ids.insert(comparison_actions.begin(), comparison_actions.end());
    if (stored_flag) {
      ids.insert(*stored_flag);
    }
    return ids;
  }
};

class IfFactory : public TofinoModuleFactory {
public:
  IfFactory() : TofinoModuleFactory(ModuleType::Tofino_If, "If") {}

protected:
  virtual std::optional<spec_impl_t> speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const override;
  virtual std::vector<impl_t> process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const override;
  virtual std::unique_ptr<Module> create(const BDD *bdd, const Context &ctx, const BDDNode *node) const override;

public:
  static std::vector<If::condition_t> get_compatible_conditions(const TNA &tna, klee::ref<klee::Expr> condition);

  // The same for a condition that may hold ORs: the alternatives it comes down to, each a list of
  // conditions that must all be met. Empty when some alternative cannot be tested in the data plane.
  static std::vector<std::vector<If::condition_t>> get_compatible_alternatives(const TNA &tna, klee::ref<klee::Expr> condition);
};

} // namespace Tofino
} // namespace LibSynapse