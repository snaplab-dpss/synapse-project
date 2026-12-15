#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/ExecutionPlan.h>

#include <algorithm>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Branch;
using LibBDD::Call;
using LibBDD::call_t;

using LibCore::solver_toolbox;

namespace {

constexpr const bits_t MAX_CELL_BITS = 32;

// Whether `node` reads the symbol in any of its expressions.
bool node_reads(const BDDNode *node, const std::string &symbol) {
  if (node->get_type() == BDDNodeType::Branch) {
    return LibCore::expr_reads_symbol(dynamic_cast<const Branch *>(node)->get_condition(), symbol);
  }
  if (node->get_type() != BDDNodeType::Call) {
    return false;
  }
  const call_t &call = dynamic_cast<const Call *>(node)->get_call();
  for (const auto &[name, arg] : call.args) {
    if ((!arg.expr.isNull() && LibCore::expr_reads_symbol(arg.expr, symbol)) || (!arg.in.isNull() && LibCore::expr_reads_symbol(arg.in, symbol))) {
      return true;
    }
  }
  return false;
}

// The min/max calls on the way from the borrow down to this return, or nothing if anything else on
// that way reads the cell: the register is read where the return is, not before.
std::optional<std::vector<const Call *>> calls_between(const Call *vector_borrow, const Call *vector_return, const std::string &cell_symbol) {
  std::vector<const Call *> calls;
  for (const BDDNode *node = vector_return->get_prev(); node != vector_borrow; node = node->get_prev()) {
    if (!node) {
      return {};
    }
    const bool is_call          = node->get_type() == BDDNodeType::Call;
    const std::string &function = is_call ? dynamic_cast<const Call *>(node)->get_call().function_name : "";
    if (function == "min" || function == "max") {
      calls.push_back(dynamic_cast<const Call *>(node));
    } else if (node_reads(node, cell_symbol)) {
      return {};
    }
  }
  return calls;
}

// cell + something, at the cell's width, however the C widened the two before adding them.
std::optional<klee::ref<klee::Expr>> added_to_cell(klee::ref<klee::Expr> cell, klee::ref<klee::Expr> written, const std::string &cell_symbol) {
  klee::ref<klee::Expr> sum = LibCore::strip_width_casts(written);
  if (sum->getKind() != klee::Expr::Add) {
    return {};
  }

  for (unsigned side = 0; side < 2; side++) {
    if (LibCore::strip_width_casts(sum->getKid(side))->compare(*cell) != 0) {
      continue;
    }
    klee::ref<klee::Expr> operand = LibCore::resize_expr(sum->getKid(1 - side), cell->getWidth());
    if (LibCore::expr_reads_symbol(operand, cell_symbol)) {
      continue;
    }
    if (solver_toolbox.are_exprs_always_equal(written, solver_toolbox.exprBuilder->Add(cell, operand))) {
      return operand;
    }
  }

  return {};
}

// min/max(cell, something), computed by a call between the borrow and the return.
std::optional<register_modification_t> min_max_of_cell(klee::ref<klee::Expr> cell, klee::ref<klee::Expr> written,
                                                       const std::vector<const Call *> &between) {
  for (const Call *call_node : between) {
    const call_t &call = call_node->get_call();
    const bool is_min  = call.function_name == "min";
    if (!is_min && call.function_name != "max") {
      continue;
    }
    if (!solver_toolbox.are_exprs_always_equal(written, LibCore::resize_expr(call.ret, cell->getWidth()))) {
      continue;
    }

    klee::ref<klee::Expr> a = call.args.at("a").expr;
    klee::ref<klee::Expr> b = call.args.at("b").expr;
    for (unsigned side = 0; side < 2; side++) {
      klee::ref<klee::Expr> mine  = side == 0 ? a : b;
      klee::ref<klee::Expr> other = side == 0 ? b : a;
      if (!solver_toolbox.are_exprs_always_equal(mine, LibCore::resize_expr(cell, mine->getWidth()))) {
        continue;
      }
      // A minimum is never above the cell. A maximum fits the cell only if the other side does.
      if (!is_min && LibCore::max_value_bits(other) > cell->getWidth()) {
        return {};
      }
      return register_modification_t{is_min ? RegisterModificationKind::Min : RegisterModificationKind::Max,
                                     LibCore::resize_expr(other, cell->getWidth()), call_node};
    }
  }
  return {};
}

} // namespace

std::optional<register_modification_t> TofinoModuleFactory::get_register_modification(const Call *vector_return) {
  if (vector_return->get_call().function_name != "vector_return" || !vector_return->is_vector_write()) {
    return {};
  }

  const Call *vector_borrow = vector_return->get_vector_borrow_from_return();
  if (!vector_borrow) {
    return {};
  }

  klee::ref<klee::Expr> cell    = vector_borrow->get_call().extra_vars.at("borrowed_cell").second;
  klee::ref<klee::Expr> written = vector_return->get_call().args.at("value").in;
  if (cell->getWidth() > MAX_CELL_BITS || written->getWidth() != cell->getWidth()) {
    return {};
  }

  const std::string cell_symbol = vector_borrow->get_local_symbol("vector_data").name;

  // Something between the two reads the cell: the borrow was a register read of its own, the cell
  // is a value like any other by now, and the return writes whatever it writes.
  const std::optional<std::vector<const Call *>> between = calls_between(vector_borrow, vector_return, cell_symbol);
  if (!between) {
    if (!expr_is_materializable(written)) {
      return {};
    }
    return register_modification_t{RegisterModificationKind::Write, written, nullptr};
  }

  std::optional<register_modification_t> modification = min_max_of_cell(cell, written, *between);
  if (!modification) {
    if (const std::optional<klee::ref<klee::Expr>> operand = added_to_cell(cell, written, cell_symbol)) {
      modification = register_modification_t{RegisterModificationKind::Add, *operand, nullptr};
    } else if (!LibCore::expr_reads_symbol(written, cell_symbol)) {
      modification = register_modification_t{RegisterModificationKind::Write, written, nullptr};
    }
  }

  // The operand is computed into a field ahead of the action.
  if (!modification || LibCore::expr_reads_symbol(modification->operand, cell_symbol) || !expr_is_materializable(modification->operand)) {
    return {};
  }

  return modification;
}

bool TofinoModuleFactory::reads_old_cell_later(const Call *vector_return) {
  const Call *vector_borrow = vector_return->get_vector_borrow_from_return();
  if (!vector_borrow || !vector_return->get_next()) {
    return false;
  }

  const std::string cell_symbol = vector_borrow->get_local_symbol("vector_data").name;
  klee::ref<klee::Expr> written = vector_return->get_call().args.at("value").in;

  const auto needs_old_cell = [&](klee::ref<klee::Expr> expr) {
    return !expr.isNull() && LibCore::expr_reads_symbol(expr, cell_symbol) && !LibCore::has_subexpr_equal_to(expr, written);
  };

  bool found = false;
  vector_return->get_next()->visit_nodes([&](const BDDNode *node) {
    if (node->get_type() == BDDNodeType::Call) {
      const call_t &call = dynamic_cast<const Call *>(node)->get_call();
      for (const auto &[name, arg] : call.args) {
        found |= needs_old_cell(arg.expr) || needs_old_cell(arg.in);
      }
    } else if (node->get_type() == BDDNodeType::Branch) {
      found |= needs_old_cell(dynamic_cast<const Branch *>(node)->get_condition());
    }
    return found ? BDDNodeVisitAction::Stop : BDDNodeVisitAction::Continue;
  });
  return found;
}

bool TofinoModuleFactory::reads_written_cell_later(const Call *vector_return) {
  if (!vector_return->get_next()) {
    return false;
  }

  klee::ref<klee::Expr> written = vector_return->get_call().args.at("value").in;
  if (LibCore::is_constant(written)) {
    return false;
  }

  bool found = false;
  vector_return->get_next()->visit_nodes([&](const BDDNode *node) {
    if (node->get_type() == BDDNodeType::Call) {
      const call_t &call = dynamic_cast<const Call *>(node)->get_call();
      for (const auto &[name, arg] : call.args) {
        found |= (!arg.expr.isNull() && LibCore::has_subexpr_equal_to(arg.expr, written)) ||
                 (!arg.in.isNull() && LibCore::has_subexpr_equal_to(arg.in, written));
      }
    } else if (node->get_type() == BDDNodeType::Branch) {
      found |= LibCore::has_subexpr_equal_to(dynamic_cast<const Branch *>(node)->get_condition(), written);
    }
    return found ? BDDNodeVisitAction::Stop : BDDNodeVisitAction::Continue;
  });
  return found;
}

bool TofinoModuleFactory::is_absorbed_by_register_modification(const BDDNode *node) { return absorbing_return(node) != nullptr; }

const Call *TofinoModuleFactory::absorbing_return(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return nullptr;
  }
  const std::string &function = dynamic_cast<const Call *>(node)->get_call().function_name;
  if (function != "min" && function != "max") {
    return nullptr;
  }

  // The return it feeds comes after it, with nothing but calls in between.
  for (const BDDNode *next = node->get_next(); next && next->get_type() == BDDNodeType::Call; next = next->get_next()) {
    const Call *call_node = dynamic_cast<const Call *>(next);
    if (call_node->get_call().function_name != "vector_return") {
      continue;
    }
    const std::optional<register_modification_t> modification = get_register_modification(call_node);
    if (modification && modification->absorbed == node) {
      return call_node;
    }
  }
  return nullptr;
}

} // namespace Tofino
} // namespace LibSynapse
