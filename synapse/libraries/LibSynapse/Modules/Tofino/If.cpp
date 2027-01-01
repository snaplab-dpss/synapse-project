#include <LibSynapse/Modules/Tofino/If.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/Modules/Tofino/Then.h>
#include <LibSynapse/Modules/Tofino/Else.h>
#include <LibSynapse/ExecutionPlan.h>

#include <LibCore/Math.h>
#include <LibCore/Expr.h>

#include <klee/Expr/ExprVisitor.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Branch;
using LibCore::expr_addr_to_obj_addr;
using LibCore::is_power_of_two;
using LibCore::is_readLSB;
using LibCore::simplify_conditional;
using LibCore::symbolic_read_t;
using LibCore::symbolic_reads_t;

namespace {

class PHVBytesRetriever : public klee::ExprVisitor::ExprVisitor {
private:
  symbolic_reads_t symbolic_reads;
  bytes_t used_phv_bytes;

public:
  PHVBytesRetriever() : used_phv_bytes(0) {}

  Action visitRead(const klee::ReadExpr &e) override final {
    assert(e.index->getKind() == klee::Expr::Kind::Constant && "Non-constant index");

    const klee::ConstantExpr *index_const = llvm::dyn_cast<klee::ConstantExpr>(e.index.get());
    const bytes_t byte                    = index_const->getZExtValue();
    const std::string name                = e.updates.root->name;
    const symbolic_read_t symbolic_read{byte, name};

    if (!symbolic_reads.contains(symbolic_read)) {
      symbolic_reads.insert({byte, name});
      used_phv_bytes += 1;
    }

    return Action::doChildren();
  }

  Action visitExtract(const klee::ExtractExpr &e) override final {
    // A bit-slice only consumes the extracted bytes, regardless of how wide the
    // underlying value is. Don't recurse into the child (which is the full value).
    used_phv_bytes += (e.width + 7) / 8;
    return Action::skipChildren();
  }

  Action visitExpr(const klee::Expr &e) override final {
    if (e.getKind() == klee::Expr::Kind::Read) {
      return Action::doChildren();
    }

    for (size_t i = 0; i < e.getNumKids(); i++) {
      klee::ref<klee::Expr> kid = e.getKid(i);
      if (kid->getKind() == klee::Expr::Constant) {
        const u64 value = solver_toolbox.value_from_expr(kid);

        // If the value is 1 less than a power of two, the compiler can optimize it to not consume PHV resources.
        if (is_power_of_two(value + 1)) {
          continue;
        }

        const bytes_t width = kid->getWidth() / 8;
        used_phv_bytes += width;
      }
    }

    return Action::doChildren();
  }

  bytes_t get_used_phv_bytes() const { return used_phv_bytes; }
};

std::vector<klee::ref<klee::Expr>> split_condition(klee::ref<klee::Expr> condition) {
  std::vector<klee::ref<klee::Expr>> conditions;

  switch (condition->getKind()) {
  case klee::Expr::Kind::And: {
    klee::ref<klee::Expr> lhs = condition->getKid(0);
    klee::ref<klee::Expr> rhs = condition->getKid(1);

    std::vector<klee::ref<klee::Expr>> lhs_conds = split_condition(lhs);
    std::vector<klee::ref<klee::Expr>> rhs_conds = split_condition(rhs);

    conditions.insert(conditions.end(), lhs_conds.begin(), lhs_conds.end());
    conditions.insert(conditions.end(), rhs_conds.begin(), rhs_conds.end());
  } break;
  default: {
    conditions.push_back(condition);
  }
  }

  return conditions;
}

std::optional<If::phv_limitation_workaround_t> get_phv_limitation_workaround(klee::ref<klee::Expr> expr) {
  static const std::map<std::pair<klee::Expr::Width, klee::Expr::Kind>, If::ConditionActionHelper> kind_to_action_helper{
      {{klee::Expr::Int32, klee::Expr::Kind::Eq}, If::ConditionActionHelper::None},
      {{klee::Expr::Int32, klee::Expr::Kind::Ne}, If::ConditionActionHelper::None},
      {{klee::Expr::Int32, klee::Expr::Kind::Sle}, If::ConditionActionHelper::CheckSignBitForLessThanOrEqual32b},
      {{klee::Expr::Int32, klee::Expr::Kind::Slt}, If::ConditionActionHelper::CheckSignBitForLessThan32b},
      {{klee::Expr::Int32, klee::Expr::Kind::Sge}, If::ConditionActionHelper::CheckSignBitForGreaterThanOrEqual32b},
      {{klee::Expr::Int32, klee::Expr::Kind::Sgt}, If::ConditionActionHelper::CheckSignBitForGreaterThan32b},
  };

  bool negated = false;
  if (expr->getKind() == klee::Expr::Kind::Not) {
    expr    = expr->getKid(0);
    negated = true;
  }

  if (expr->getNumKids() != 2) {
    return {};
  }

  const klee::Expr::Width width = expr->getKid(0)->getWidth();
  const klee::Expr::Kind kind   = expr->getKind();

  if (width == klee::Expr::Int32) {
    // Every unsigned inequality is `x < y` or `x <= y` for some operand order, and the negation
    // of one is the other with the operands swapped.
    klee::ref<klee::Expr> lhs = expr->getKid(0);
    klee::ref<klee::Expr> rhs = expr->getKid(1);
    std::optional<bool> strict;
    switch (kind) {
    case klee::Expr::Kind::Ult:
      strict = true;
      break;
    case klee::Expr::Kind::Ule:
      strict = false;
      break;
    case klee::Expr::Kind::Ugt:
      strict = true;
      std::swap(lhs, rhs);
      break;
    case klee::Expr::Kind::Uge:
      strict = false;
      std::swap(lhs, rhs);
      break;
    default:
      break;
    }
    if (strict) {
      if (negated) {
        strict = !*strict;
        std::swap(lhs, rhs);
      }
      return If::phv_limitation_workaround_t(*strict ? If::ConditionActionHelper::CheckTopBitsForUnsignedLessThan32b
                                                     : If::ConditionActionHelper::CheckTopBitsForUnsignedLessThanOrEqual32b,
                                             lhs, rhs);
    }
  }

  if (negated) {
    return {};
  }

  auto found_it = kind_to_action_helper.find({width, kind});
  if (found_it == kind_to_action_helper.end()) {
    return {};
  }

  return If::phv_limitation_workaround_t(found_it->second, expr->getKid(0), expr->getKid(1));
}

// Rewrite an unsigned comparison-with-constant that exceeds the gateway PHV limit
// into an equivalent expression built from narrow slices, so it fits. Returns the
// rewritten (equivalent) condition, or nullopt when no OR-free rewrite exists
// (multi-chunk constant, non-constant rhs, or a direction that would need an OR).
//   a < C, C < 2^N and a = ZExt(y:N)  -> y < C          (operand already narrow)
//   a < C, C < 2^k <= width(a)        -> a[hi]==0 && a[lo] < C   (guarded slice)
std::optional<klee::ref<klee::Expr>> rewrite_constant_comparison(klee::ref<klee::Expr> expr) {
  const klee::Expr::Kind kind = expr->getKind();
  if (kind != klee::Expr::Kind::Ult && kind != klee::Expr::Kind::Ule) {
    return {};
  }

  klee::ref<klee::Expr> lhs = expr->getKid(0);
  klee::ref<klee::Expr> rhs = expr->getKid(1);

  const klee::ConstantExpr *constant = llvm::dyn_cast<klee::ConstantExpr>(rhs.get());
  if (!constant || llvm::dyn_cast<klee::ConstantExpr>(lhs.get())) {
    return {};
  }

  u64 c        = constant->getZExtValue();
  auto rebuild = [&](klee::ref<klee::Expr> l, klee::ref<klee::Expr> r) {
    return kind == klee::Expr::Kind::Ult ? solver_toolbox.exprBuilder->Ult(l, r) : solver_toolbox.exprBuilder->Ule(l, r);
  };

  // Algebraic step: `(x + a) <op> C`  =>  `x <op> (C - a)` (constant `a` moved to the
  // RHS), so the gateway compares the bare value `x` -- a gateway can't evaluate the
  // add, and bf-p4c folds a materialized `meta.t = x + a; if (meta.t <op> C)` back into
  // the arithmetic. The high-zero guard added by the slicing below bounds `x` so the
  // move is sound (x + a doesn't wrap in that regime). Only when C >= a (no underflow).
  if (lhs->getKind() == klee::Expr::Kind::Add) {
    klee::ref<klee::Expr> a0 = lhs->getKid(0);
    klee::ref<klee::Expr> a1 = lhs->getKid(1);
    klee::ref<klee::Expr> add_var;
    const klee::ConstantExpr *add_const = llvm::dyn_cast<klee::ConstantExpr>(a0.get());
    if (add_const) {
      add_var = a1;
    } else if ((add_const = llvm::dyn_cast<klee::ConstantExpr>(a1.get()))) {
      add_var = a0;
    }
    if (!add_const) {
      return {};
    }
    const u64 a = add_const->getZExtValue();
    if (c < a) {
      return {}; // `x + a <op> C` with C < a: can't move without wraparound reasoning.
    }
    lhs = add_var;
    c   = c - a;
  }

  // The operand is already a zero-extension of a narrow value: compare the narrow
  // value directly against a same-width constant, no guard needed.
  if (lhs->getKind() == klee::Expr::Kind::ZExt) {
    klee::ref<klee::Expr> inner = lhs->getKid(0);
    const bits_t n              = inner->getWidth();
    if (n < 64 && c < (1ull << n)) {
      return rebuild(inner, solver_toolbox.exprBuilder->Constant(c, n));
    }
    return {};
  }

  // Genuinely wide operand: slice at the smallest byte boundary that contains C,
  // guard that the high part is zero, and compare the low part.
  const bits_t w = lhs->getWidth();
  bits_t k       = 8;
  while (k < w && (c >> k) != 0) {
    k += 8;
  }
  if (k >= w) {
    return {};
  }

  klee::ref<klee::Expr> high      = solver_toolbox.exprBuilder->Extract(lhs, k, w - k);
  klee::ref<klee::Expr> low       = solver_toolbox.exprBuilder->Extract(lhs, 0, k);
  klee::ref<klee::Expr> high_zero = solver_toolbox.exprBuilder->Eq(high, solver_toolbox.exprBuilder->Constant(0, w - k));
  klee::ref<klee::Expr> low_cmp   = rebuild(low, solver_toolbox.exprBuilder->Constant(c, k));

  return solver_toolbox.exprBuilder->And(high_zero, low_cmp);
}

} // namespace

// `value` in its `width` low bits.
klee::ref<klee::Expr> low_bits(klee::ref<klee::Expr> value, bits_t width) {
  while (value->getKind() == klee::Expr::ZExt && value->getKid(0)->getWidth() >= width) {
    value = value->getKid(0);
  }
  if (value->getWidth() == width) {
    return value;
  }
  if (value->getKind() == klee::Expr::ZExt) {
    return klee::ZExtExpr::create(value->getKid(0), width);
  }
  return klee::ExtractExpr::create(value, 0, width);
}

// `expr` with every "low bits of a sum, difference or product" turned into the sum, difference
// or product of the operands' low bits, which is the same number. The operand the gateway needs
// computed is then as wide as what the condition reads of it; computed whole, a 32-bit sum of a
// widened 16-bit field of which 16 bits are read is an action bf-p4c cannot allocate.
klee::ref<klee::Expr> narrow_arithmetic_read_in_low_bits(klee::ref<klee::Expr> expr) {
  // Only where an operand is a widened value the read fits in: of operands that are wide in their
  // own right, a slice of the computed value is what a gateway compares already (the operand is
  // computed once, its low bits compared), and a narrow sum of them is a comparison no gateway or
  // slicing takes.
  const auto narrows_a_widened_operand = [](klee::ref<klee::Expr> arithmetic, bits_t width) {
    for (unsigned i = 0; i < arithmetic->getNumKids(); i++) {
      klee::ref<klee::Expr> kid = arithmetic->getKid(i);
      if (kid->getKind() == klee::Expr::ZExt && kid->getKid(0)->getWidth() <= width) {
        return true;
      }
    }
    return false;
  };

  if (expr->getKind() == klee::Expr::Extract && llvm::dyn_cast<klee::ExtractExpr>(expr.get())->offset == 0 &&
      narrows_a_widened_operand(expr->getKid(0), expr->getWidth())) {
    klee::ref<klee::Expr> wide = expr->getKid(0);
    const bits_t width         = expr->getWidth();
    switch (wide->getKind()) {
    case klee::Expr::Add:
      return klee::AddExpr::create(low_bits(narrow_arithmetic_read_in_low_bits(wide->getKid(0)), width),
                                   low_bits(narrow_arithmetic_read_in_low_bits(wide->getKid(1)), width));
    case klee::Expr::Sub:
      return klee::SubExpr::create(low_bits(narrow_arithmetic_read_in_low_bits(wide->getKid(0)), width),
                                   low_bits(narrow_arithmetic_read_in_low_bits(wide->getKid(1)), width));
    case klee::Expr::Mul:
      return klee::MulExpr::create(low_bits(narrow_arithmetic_read_in_low_bits(wide->getKid(0)), width),
                                   low_bits(narrow_arithmetic_read_in_low_bits(wide->getKid(1)), width));
    default:
      break;
    }
  }

  if (expr->getNumKids() == 0 || expr->getKind() == klee::Expr::Read) {
    return expr;
  }
  std::vector<klee::ref<klee::Expr>> kids;
  bool changed = false;
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    kids.push_back(narrow_arithmetic_read_in_low_bits(expr->getKid(i)));
    changed |= kids.back() != expr->getKid(i);
  }
  return changed ? expr->rebuild(kids.data()) : expr;
}

// `expr` with every comparison of a widened value against a constant the value's own width holds
// made at that width, which is the same comparison (a widened value is never negative, so a
// signed comparison with a non-negative constant is the unsigned one). Widened it is a 32-bit
// comparison, which no gateway takes (12 bits against a constant at most), and its lowering is a
// subtraction one stage and a compute action another ahead of the gateway.
klee::ref<klee::Expr> narrow_widened_comparisons(klee::ref<klee::Expr> expr) {
  switch (expr->getKind()) {
  case klee::Expr::Eq:
  case klee::Expr::Ne:
  case klee::Expr::Ult:
  case klee::Expr::Ule:
  case klee::Expr::Ugt:
  case klee::Expr::Uge:
  case klee::Expr::Slt:
  case klee::Expr::Sle:
  case klee::Expr::Sgt:
  case klee::Expr::Sge: {
    klee::ref<klee::Expr> kids[2] = {expr->getKid(0), expr->getKid(1)};
    for (unsigned side = 0; side < 2; side++) {
      klee::ref<klee::Expr> widened  = kids[side];
      klee::ref<klee::Expr> constant = kids[1 - side];
      if (widened->getKind() != klee::Expr::ZExt || !LibCore::is_constant(constant)) {
        continue;
      }
      klee::ref<klee::Expr> value = widened->getKid(0);
      const u64 bound             = LibCore::solver_toolbox.value_from_expr(constant);
      if (value->getWidth() >= 64 || bound >= (1ull << value->getWidth())) {
        continue;
      }
      const bits_t width = widened->getWidth();
      if (width < 64 && (bound >> (width - 1)) != 0 && expr->getKind() >= klee::Expr::Slt) {
        continue; // a negative constant
      }
      kids[side]     = value;
      kids[1 - side] = LibCore::solver_toolbox.exprBuilder->Constant(bound, value->getWidth());
      switch (expr->getKind()) {
      case klee::Expr::Slt:
        return klee::UltExpr::create(kids[0], kids[1]);
      case klee::Expr::Sle:
        return klee::UleExpr::create(kids[0], kids[1]);
      case klee::Expr::Sgt:
        return klee::UgtExpr::create(kids[0], kids[1]);
      case klee::Expr::Sge:
        return klee::UgeExpr::create(kids[0], kids[1]);
      default:
        return expr->rebuild(kids);
      }
    }
    return expr;
  }
  default:
    break;
  }

  if (expr->getNumKids() == 0 || expr->getKind() == klee::Expr::Read) {
    return expr;
  }
  std::vector<klee::ref<klee::Expr>> kids;
  bool changed = false;
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    kids.push_back(narrow_widened_comparisons(expr->getKid(i)));
    changed |= kids.back() != expr->getKid(i);
  }
  return changed ? expr->rebuild(kids.data()) : expr;
}

// Collect the topmost arithmetic sub-expressions of `expr` (Add/Sub/Mul/*Div/*Rem). A
// Tofino gateway can compare fields, constants and bit-slices, but cannot evaluate
// arithmetic; such operands must be materialized into metadata before the gateway.
void collect_materializable_operands(klee::ref<klee::Expr> expr, std::vector<klee::ref<klee::Expr>> &out) {
  if (expr.isNull()) {
    return;
  }
  switch (expr->getKind()) {
  case klee::Expr::Add:
  case klee::Expr::Sub:
  case klee::Expr::Mul:
  case klee::Expr::UDiv:
  case klee::Expr::SDiv:
  case klee::Expr::URem:
  case klee::Expr::SRem:
    out.push_back(expr); // materialize the whole arithmetic operand; don't recurse in
    return;
  default:
    break;
  }
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    collect_materializable_operands(expr->getKid(i), out);
  }
}

// True if a comparison in `expr` has a DIRECT arithmetic operand (e.g. `(a + b) < C`).
// A gateway can't evaluate that even though the PHV-byte estimate may say it fits, and
// bf-p4c folds a materialized `meta.t = a + b; if (meta.t < C)` back into the arithmetic
// compare -- so such comparisons must be sliced (Lever B): the arithmetic then only
// appears inside byte-Extracts, which after materialization become field-byte compares.
// (Arithmetic already nested inside an Extract is fine and is not flagged.)
bool has_direct_arithmetic_comparison_operand(klee::ref<klee::Expr> expr) {
  if (expr.isNull()) {
    return false;
  }
  auto is_arith = [](klee::Expr::Kind k) {
    return k == klee::Expr::Add || k == klee::Expr::Sub || k == klee::Expr::Mul || k == klee::Expr::UDiv || k == klee::Expr::SDiv ||
           k == klee::Expr::URem || k == klee::Expr::SRem;
  };
  switch (expr->getKind()) {
  case klee::Expr::Eq:
  case klee::Expr::Ne:
  case klee::Expr::Ult:
  case klee::Expr::Ule:
  case klee::Expr::Ugt:
  case klee::Expr::Uge:
  case klee::Expr::Slt:
  case klee::Expr::Sle:
  case klee::Expr::Sgt:
  case klee::Expr::Sge:
    for (unsigned i = 0; i < expr->getNumKids(); i++) {
      if (is_arith(expr->getKid(i)->getKind())) {
        return true;
      }
    }
    break;
  default:
    break;
  }
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    if (has_direct_arithmetic_comparison_operand(expr->getKid(i))) {
      return true;
    }
  }
  return false;
}

namespace {

constexpr const size_t MAX_ALTERNATIVES = 8;

bool is_bool(klee::ref<klee::Expr> expr, klee::Expr::Kind kind) { return expr->getKind() == kind && expr->getWidth() == klee::Expr::Bool; }

// What `condition` negates, however KLEE wrote the negation: !x, or x == false.
klee::ref<klee::Expr> negated(klee::ref<klee::Expr> condition) {
  if (is_bool(condition, klee::Expr::Not)) {
    return condition->getKid(0);
  }
  if (is_bool(condition, klee::Expr::Eq) && condition->getKid(0)->getWidth() == klee::Expr::Bool && LibCore::is_constant(condition->getKid(0)) &&
      solver_toolbox.value_from_expr(condition->getKid(0)) == 0) {
    return condition->getKid(1);
  }
  return nullptr;
}

bool holds_or(klee::ref<klee::Expr> condition) {
  if (is_bool(condition, klee::Expr::Or)) {
    return true;
  }
  if (is_bool(condition, klee::Expr::And)) {
    return holds_or(condition->getKid(0)) || holds_or(condition->getKid(1));
  }
  if (klee::ref<klee::Expr> inner = negated(condition); !inner.isNull()) {
    // Negating an AND makes an OR of it.
    return is_bool(inner, klee::Expr::And) || is_bool(inner, klee::Expr::Or) ? true : holds_or(inner);
  }
  return false;
}

// The alternatives of a condition: it holds when every condition of any one of them does. Nothing
// when there would be too many.
std::optional<std::vector<std::vector<klee::ref<klee::Expr>>>> alternatives_of(klee::ref<klee::Expr> condition) {
  using alternatives_t = std::vector<std::vector<klee::ref<klee::Expr>>>;

  const auto either = [](klee::ref<klee::Expr> a, klee::ref<klee::Expr> b) -> std::optional<alternatives_t> {
    std::optional<alternatives_t> left  = alternatives_of(a);
    std::optional<alternatives_t> right = alternatives_of(b);
    if (!left || !right || left->size() + right->size() > MAX_ALTERNATIVES) {
      return {};
    }
    left->insert(left->end(), right->begin(), right->end());
    return left;
  };

  const auto both = [](klee::ref<klee::Expr> a, klee::ref<klee::Expr> b) -> std::optional<alternatives_t> {
    const std::optional<alternatives_t> left  = alternatives_of(a);
    const std::optional<alternatives_t> right = alternatives_of(b);
    if (!left || !right || left->size() * right->size() > MAX_ALTERNATIVES) {
      return {};
    }
    alternatives_t product;
    for (const std::vector<klee::ref<klee::Expr>> &l : *left) {
      for (const std::vector<klee::ref<klee::Expr>> &r : *right) {
        product.push_back(l);
        product.back().insert(product.back().end(), r.begin(), r.end());
      }
    }
    return product;
  };

  const auto no = [](klee::ref<klee::Expr> e) { return solver_toolbox.exprBuilder->Not(e); };

  if (is_bool(condition, klee::Expr::Or)) {
    return either(condition->getKid(0), condition->getKid(1));
  }
  if (is_bool(condition, klee::Expr::And)) {
    return both(condition->getKid(0), condition->getKid(1));
  }
  if (klee::ref<klee::Expr> inner = negated(condition); !inner.isNull()) {
    if (is_bool(inner, klee::Expr::Or)) {
      return both(no(inner->getKid(0)), no(inner->getKid(1)));
    }
    if (is_bool(inner, klee::Expr::And)) {
      return either(no(inner->getKid(0)), no(inner->getKid(1)));
    }
    if (klee::ref<klee::Expr> twice = negated(inner); !twice.isNull()) {
      return alternatives_of(twice);
    }
  }
  return alternatives_t{{condition}};
}

} // namespace

std::vector<std::vector<If::condition_t>> IfFactory::get_compatible_alternatives(const TNA &tna, klee::ref<klee::Expr> condition) {
  // Without an OR the condition is one alternative, split as it always was.
  if (!holds_or(condition)) {
    const std::vector<If::condition_t> conditions = get_compatible_conditions(tna, condition);
    return conditions.empty() ? std::vector<std::vector<If::condition_t>>{} : std::vector<std::vector<If::condition_t>>{conditions};
  }

  const std::optional<std::vector<std::vector<klee::ref<klee::Expr>>>> alternatives = alternatives_of(condition);
  if (!alternatives) {
    return {};
  }

  std::vector<std::vector<If::condition_t>> compatible;
  for (const std::vector<klee::ref<klee::Expr>> &alternative : *alternatives) {
    std::vector<If::condition_t> conditions;
    for (klee::ref<klee::Expr> part : alternative) {
      const std::vector<If::condition_t> split = get_compatible_conditions(tna, part);
      if (split.empty()) {
        return {};
      }
      conditions.insert(conditions.end(), split.begin(), split.end());
    }
    compatible.push_back(conditions);
  }
  return compatible;
}

std::vector<If::condition_t> IfFactory::get_compatible_conditions(const TNA &tna, klee::ref<klee::Expr> condition) {
  std::vector<If::condition_t> conditions;

  // An OR is not a list of conditions that must all be met (get_compatible_alternatives).
  if (holds_or(condition)) {
    return {};
  }

  for (klee::ref<klee::Expr> sub_condition : split_condition(condition)) {
    klee::ref<klee::Expr> simplified = narrow_widened_comparisons(narrow_arithmetic_read_in_low_bits(simplify_conditional(sub_condition)));

    if (!tna.is_simple_conditional_expr(simplified)) {
      return {};
    }

    // `x < 2^k` is the same as `x <= 2^k-1`; normalize so the mask-match check below
    // (and the PHV-byte model, which treats 2^k-1 constants as free) see it.
    if (simplified->getKind() == klee::Expr::Kind::Ult) {
      const klee::ConstantExpr *rhs_const = llvm::dyn_cast<klee::ConstantExpr>(simplified->getKid(1).get());
      if (rhs_const && !llvm::dyn_cast<klee::ConstantExpr>(simplified->getKid(0).get())) {
        const u64 c = rhs_const->getZExtValue();
        if (c > 0 && is_power_of_two(c)) {
          simplified =
              solver_toolbox.exprBuilder->Ule(simplified->getKid(0), solver_toolbox.exprBuilder->Constant(c - 1, simplified->getKid(0)->getWidth()));
        }
      }
    }

    // A wide unsigned inequality against a constant must be sliced into a high-zero
    // guard + narrow byte compare: even a bare 32-bit `value <= C` exceeds a gateway's
    // range-match budget, and the PHV-byte model wrongly treats a 2^k-1 constant as
    // free (that optimization only applies to ternary/mask matches, not inequalities).
    auto is_wide_const_inequality = [](klee::ref<klee::Expr> e) {
      const klee::Expr::Kind k = e->getKind();
      if (k != klee::Expr::Kind::Ult && k != klee::Expr::Kind::Ule) {
        return false;
      }
      const klee::ConstantExpr *rhs_const = llvm::dyn_cast<klee::ConstantExpr>(e->getKid(1).get());
      const bool lhs_const                = llvm::dyn_cast<klee::ConstantExpr>(e->getKid(0).get()) != nullptr;
      if (!rhs_const || lhs_const || e->getKid(0)->getWidth() <= 8) {
        return false;
      }
      // `x <= 2^k-1` is `x & ~(2^k-1) == 0`: a plain mask match on the high bits, which
      // bf-p4c lowers without a range match (e.g. `min_estimate <= 131071`). Not wide.
      if (k == klee::Expr::Kind::Ule && is_power_of_two(rhs_const->getZExtValue() + 1)) {
        return false;
      }
      return true;
    };

    // A direct arithmetic comparison operand or a wide inequality must be sliced (see
    // above), even if the PHV-byte estimate says it fits; else take the raw-gateway path.
    if (!has_direct_arithmetic_comparison_operand(simplified) && !is_wide_const_inequality(simplified) && tna.condition_meets_phv_limit(simplified)) {
      If::condition_t cond(simplified);
      collect_materializable_operands(simplified, cond.operands_to_materialize);
      conditions.push_back(cond);
      continue;
    }

    // Doesn't fit a gateway. First try to rewrite a constant comparison into an
    // equivalent expression of narrow slices, then feed that back through the
    // same pipeline (split_condition + re-validation) so the If module ends up
    // with ready-to-emit sub-conditions.
    // The slices may not fit either (a 16-bit range is still beyond a gateway); then the
    // original comparison gets the sign-bit lowering below.
    if (std::optional<klee::ref<klee::Expr>> rewritten = rewrite_constant_comparison(simplified)) {
      std::vector<If::condition_t> sub = get_compatible_conditions(tna, *rewritten);
      if (!sub.empty()) {
        conditions.insert(conditions.end(), sub.begin(), sub.end());
        continue;
      }
    }

    // Fall back to the sign-bit render-helpers (single gateway).
    if (std::optional<If::phv_limitation_workaround_t> phv_limitation_workaround = get_phv_limitation_workaround(simplified)) {
      conditions.push_back({simplified, *phv_limitation_workaround});
      continue;
    }

    // Cannot lower this condition on Tofino: decline so the search backtracks.
    return {};
  }

  return conditions;
}

namespace {

// The alternatives one after the other, and how long each is (nothing for a single one).
struct flat_alternatives_t {
  std::vector<If::condition_t> conditions;
  std::vector<size_t> sizes;
};

flat_alternatives_t flatten(const std::vector<std::vector<If::condition_t>> &alternatives) {
  flat_alternatives_t flat;
  for (const std::vector<If::condition_t> &alternative : alternatives) {
    flat.conditions.insert(flat.conditions.end(), alternative.begin(), alternative.end());
    if (alternatives.size() > 1) {
      flat.sizes.push_back(alternative.size());
    }
  }
  return flat;
}

// The distinct arithmetic operands the gateway needs computed ahead of it, with the op ids
// they get, in the order of the conditions.
std::vector<If::materialized_operand_t> get_operands_to_materialize(const BDDNode *node, const std::vector<If::condition_t> &conditions) {
  std::vector<If::materialized_operand_t> operands;
  for (const If::condition_t &condition : conditions) {
    for (const klee::ref<klee::Expr> &operand : condition.operands_to_materialize) {
      const bool seen = std::any_of(operands.begin(), operands.end(), [&operand](const If::materialized_operand_t &o) {
        return solver_toolbox.are_exprs_always_equal(o.expr, operand);
      });
      if (seen) {
        continue;
      }
      const std::string op_id = "cond_operand_" + std::to_string(node->get_id()) + "_" + std::to_string(operands.size());
      operands.push_back({operand, op_id, ""});
    }
  }
  return operands;
}

// The ops of the comparisons a gateway cannot make, one list per such condition, in the order
// they run: the operand that has to be computed into a field first (an unsigned comparison reads
// its top bit), then the subtraction whose sign the gateway reads.
struct comparison_ops_t {
  klee::ref<klee::Expr> lhs;
  klee::ref<klee::Expr> rhs;
  std::vector<std::string> op_ids;
};

std::vector<comparison_ops_t> get_comparison_ops(const BDDNode *node, const std::vector<If::condition_t> &conditions) {
  const auto computed = [](klee::ref<klee::Expr> operand) {
    switch (operand->getKind()) {
    case klee::Expr::Add:
    case klee::Expr::Sub:
    case klee::Expr::Mul:
    case klee::Expr::UDiv:
    case klee::Expr::URem:
      return true;
    default:
      return false;
    }
  };

  std::vector<comparison_ops_t> comparisons;
  for (const If::condition_t &condition : conditions) {
    const If::phv_limitation_workaround_t &workaround = condition.phv_limitation_workaround;
    const std::string base                            = "cond_" + std::to_string(node->get_id()) + "_" + std::to_string(comparisons.size());
    comparison_ops_t comparison{workaround.lhs, workaround.rhs, {}};
    switch (workaround.action_helper) {
    case If::ConditionActionHelper::None:
      continue;
    case If::ConditionActionHelper::CheckTopBitsForUnsignedLessThan32b:
    case If::ConditionActionHelper::CheckTopBitsForUnsignedLessThanOrEqual32b:
      if (computed(workaround.lhs) || computed(workaround.rhs)) {
        comparison.op_ids.push_back(base + "_operand");
      }
      break;
    case If::ConditionActionHelper::CheckSignBitForLessThan32b:
    case If::ConditionActionHelper::CheckSignBitForLessThanOrEqual32b:
    case If::ConditionActionHelper::CheckSignBitForGreaterThan32b:
    case If::ConditionActionHelper::CheckSignBitForGreaterThanOrEqual32b:
      break;
    }
    comparison.op_ids.push_back(base + "_diff");
    comparisons.push_back(comparison);
  }
  return comparisons;
}

DS_ID build_stored_flag_step_id(const BDDNode *node) { return "cond_" + std::to_string(node->get_id()) + "_flag"; }

bool needs_stored_flag(const TNA &tna, const std::vector<If::condition_t> &conditions, const std::vector<size_t> &alternatives) {
  if (conditions.size() == 1 && alternatives.empty()) {
    return false;
  }
  klee::ref<klee::Expr> all;
  for (const If::condition_t &condition : conditions) {
    if (condition.phv_limitation_workaround.action_helper != If::ConditionActionHelper::None || !condition.operands_to_materialize.empty()) {
      return true;
    }
    all = all.isNull() ? condition.expr : solver_toolbox.exprBuilder->And(all, condition.expr);
  }
  return alternatives.empty() && !tna.condition_meets_phv_limit(all);
}

// Places the materialized operands, then the comparisons' ops; `comparison_actions` gets the
// action of each of the latter. The id of the last action placed, nothing when one has no stage.
std::optional<DS_ID> place_ahead_of_gateway(TofinoModuleFactory::ComputeStepBuilder &builder, const EP *ep, const BDDNode *node,
                                            std::vector<If::materialized_operand_t> &operands, const std::vector<comparison_ops_t> &comparisons,
                                            const speculations_t *speculations, std::vector<DS_ID> &comparison_actions,
                                            const std::vector<If::condition_t> &conditions_behind_stored_flag, std::optional<DS_ID> &stored_flag) {
  std::optional<DS_ID> last;
  if (!operands.empty()) {
    if (!TofinoModuleFactory::place_operand_ops(builder, ep, node, operands, speculations)) {
      return {};
    }
    last = operands.back().action_id;
  }

  comparison_actions.clear();
  for (const comparison_ops_t &comparison : comparisons) {
    std::unordered_set<DS_ID> deps = TofinoContext::get_control_deps(ep, node, speculations);
    for (klee::ref<klee::Expr> operand : {comparison.lhs, comparison.rhs}) {
      const std::unordered_set<DS_ID> dataflow =
          speculations ? TofinoContext::get_dataflow_deps(ep, node, operand, *speculations) : TofinoContext::get_dataflow_deps(ep, node, operand);
      deps.insert(dataflow.begin(), dataflow.end());
    }
    for (const If::materialized_operand_t &operand : operands) {
      deps.insert(operand.action_id);
    }
    for (const std::string &op_id : comparison.op_ids) {
      const std::optional<DS_ID> action = builder.place({.id      = op_id,
                                                         .kind    = ComputeOpKind::ALU,
                                                         .width   = 32,
                                                         .fn      = "",
                                                         .args    = {comparison.lhs, comparison.rhs},
                                                         .out     = nullptr,
                                                         .in_hash = false},
                                                        deps);
      if (!action) {
        return {};
      }
      comparison_actions.push_back(*action);
      deps = {*action};
      last = *action;
    }
  }

  stored_flag.reset();
  if (!conditions_behind_stored_flag.empty()) {
    std::unordered_set<DS_ID> deps = TofinoContext::get_control_deps(ep, node, speculations);
    for (const If::condition_t &condition : conditions_behind_stored_flag) {
      const std::unordered_set<DS_ID> dataflow = speculations ? TofinoContext::get_dataflow_deps(ep, node, condition.expr, *speculations)
                                                              : TofinoContext::get_dataflow_deps(ep, node, condition.expr);
      deps.insert(dataflow.begin(), dataflow.end());
    }
    for (const If::materialized_operand_t &operand : operands) {
      deps.insert(operand.action_id);
    }
    deps.insert(comparison_actions.begin(), comparison_actions.end());
    stored_flag = builder.place({.id      = build_stored_flag_step_id(node),
                                 .kind    = ComputeOpKind::ALU,
                                 .width   = FLAG_BITS,
                                 .fn      = "",
                                 .args    = {},
                                 .out     = nullptr,
                                 .in_hash = false},
                                deps);
    if (!stored_flag) {
      return {};
    }
    last = stored_flag;
  }

  return last;
}

} // namespace

std::optional<spec_impl_t> IfFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (node->get_type() != BDDNodeType::Branch) {
    return {};
  }

  const Branch *branch_node = dynamic_cast<const Branch *>(node);

  if (branch_node->is_parser_condition()) {
    return {};
  }

  // Decline branches whose condition can't be lowered onto a Tofino gateway.
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  const flat_alternatives_t flat  = flatten(get_compatible_alternatives(get_tna(ep), tofino_ctx->substituted(branch_node->get_condition())));
  const std::vector<If::condition_t> &conditions = flat.conditions;
  if (conditions.empty()) {
    return {};
  }

  std::vector<If::materialized_operand_t> operands = get_operands_to_materialize(node, conditions);
  const std::vector<comparison_ops_t> comparisons  = get_comparison_ops(node, conditions);
  const std::vector<If::condition_t> conditions_behind_stored_flag =
      needs_stored_flag(get_tna(ep), conditions, flat.sizes) ? conditions : std::vector<If::condition_t>{};
  if (operands.empty() && comparisons.empty() && conditions_behind_stored_flag.empty()) {
    return spec_impl_t(decide(ep, node), speculations.ctx);
  }

  // The operands and the comparisons are compute steps ahead of the gateway; the gateway itself
  // ends the run.
  std::vector<DS_ID> comparison_actions;
  std::optional<spec_impl_t> spec = speculate_compute_step(
      ep, node,
      [&](ComputeStepBuilder &builder) -> std::optional<DS_ID> {
        std::optional<DS_ID> stored_flag;
        return place_ahead_of_gateway(builder, ep, node, operands, comparisons, &speculations, comparison_actions, conditions_behind_stored_flag,
                                      stored_flag);
      },
      speculations);
  if (spec) {
    spec->compute_step = false;
    spec->compute_actions.clear();
  }
  return spec;
}

std::vector<impl_t> IfFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  if (node->get_type() != BDDNodeType::Branch) {
    return {};
  }

  const Branch *branch_node = dynamic_cast<const Branch *>(node);

  if (branch_node->is_parser_condition()) {
    return {};
  }

  klee::ref<klee::Expr> condition = branch_node->get_condition();
  const flat_alternatives_t flat =
      flatten(get_compatible_alternatives(get_tna(ep), ep->get_ctx().get_target_ctx<TofinoContext>()->substituted(condition)));
  const std::vector<If::condition_t> &conditions = flat.conditions;

  if (conditions.empty()) {
    return {};
  }

  assert(branch_node->get_on_true() && "Branch node without on_true");
  assert(branch_node->get_on_false() && "Branch node without on_false");

  std::vector<If::materialized_operand_t> operands = get_operands_to_materialize(node, conditions);
  const std::vector<comparison_ops_t> comparisons  = get_comparison_ops(node, conditions);
  std::vector<DS_ID> comparison_actions;
  std::unique_ptr<EP> new_ep;
  std::optional<DS_ID> stored_flag;
  const std::vector<If::condition_t> conditions_behind_stored_flag =
      needs_stored_flag(get_tna(ep), conditions, flat.sizes) ? conditions : std::vector<If::condition_t>{};
  if (operands.empty() && comparisons.empty() && conditions_behind_stored_flag.empty()) {
    new_ep = std::make_unique<EP>(*ep);
  } else {
    std::optional<compute_step_t> step = implement_compute_step(ep, node, [&](ComputeStepBuilder &builder) -> std::optional<DS_ID> {
      return place_ahead_of_gateway(builder, ep, node, operands, comparisons, nullptr, comparison_actions, conditions_behind_stored_flag,
                                    stored_flag);
    });
    if (!step) {
      return {};
    }
    new_ep = std::move(step->ep);
  }

  Module *if_module   = new If(node, condition, conditions, operands, flat.sizes, comparison_actions, stored_flag);
  Module *then_module = new Then(node);
  Module *else_module = new Else(node);

  EPNode *if_node   = new EPNode(if_module);
  EPNode *then_node = new EPNode(then_module);
  EPNode *else_node = new EPNode(else_module);

  if_node->set_children(condition, then_node, else_node);
  then_node->set_prev(if_node);
  else_node->set_prev(if_node);

  EPLeaf then_leaf(then_node, branch_node->get_on_true());
  EPLeaf else_leaf(else_node, branch_node->get_on_false());

  new_ep->process_leaf(if_node, {then_leaf, else_leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> IfFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  if (node->get_type() != BDDNodeType::Branch) {
    return {};
  }

  const Branch *branch_node = dynamic_cast<const Branch *>(node);

  if (branch_node->is_parser_condition()) {
    return {};
  }

  klee::ref<klee::Expr> condition = branch_node->get_condition();
  const Tofino::TNA &tna          = ctx.get_target_ctx<TofinoContext>()->get_tna();

  const flat_alternatives_t flat = flatten(get_compatible_alternatives(tna, ctx.get_target_ctx<TofinoContext>()->substituted(condition)));
  const std::vector<If::condition_t> &conditions   = flat.conditions;
  std::vector<If::materialized_operand_t> operands = get_operands_to_materialize(node, conditions);
  for (If::materialized_operand_t &operand : operands) {
    operand.action_id = ctx.get_target_ctx<TofinoContext>()->find_compute_action(operand.op_id);
  }
  std::vector<DS_ID> comparison_actions;
  for (const comparison_ops_t &comparison : get_comparison_ops(node, conditions)) {
    for (const std::string &op_id : comparison.op_ids) {
      comparison_actions.push_back(ctx.get_target_ctx<TofinoContext>()->find_compute_action(op_id));
    }
  }
  const std::optional<DS_ID> stored_flag =
      needs_stored_flag(tna, conditions, flat.sizes)
          ? std::optional<DS_ID>(ctx.get_target_ctx<TofinoContext>()->find_compute_action(build_stored_flag_step_id(node)))
          : std::nullopt;
  return std::make_unique<If>(node, condition, conditions, operands, flat.sizes, comparison_actions, stored_flag);
}

} // namespace Tofino
} // namespace LibSynapse