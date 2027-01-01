#include <LibSynapse/Modules/Tofino/VectorRegisterConditionalUpdate.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterLookup.h>
#include <LibSynapse/ExecutionPlan.h>

#include <functional>
#include <set>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Branch;
using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;
using LibCore::simplify_conditional;
using LibCore::solver_toolbox;
using LibCore::symbol_t;

namespace {

struct pattern_t {
  vector_register_data_t data;
  const Branch *branch;
  const Call *return_on_true;
  const Call *return_on_false;
  klee::ref<klee::Expr> condition;
  klee::ref<klee::Expr> write_on_true;
  klee::ref<klee::Expr> write_on_false;
  std::optional<VectorRegisterConditionalUpdate::pair_t> pair;
};

using pair_t = VectorRegisterConditionalUpdate::pair_t;

constexpr bits_t PAIRED_FIELD_BITS                     = 32;
constexpr int PAIRED_CELL_READ_REGISTER_ACTION_OUTPUTS = 3;

// Fields and constants compared as they are: no arithmetic, which a stateful ALU's condition has
// no room for next to the test on the cell.
bool is_plain_test(klee::ref<klee::Expr> expr) {
  switch (expr->getKind()) {
  case klee::Expr::Add:
  case klee::Expr::Sub:
  case klee::Expr::Mul:
  case klee::Expr::UDiv:
  case klee::Expr::SDiv:
  case klee::Expr::URem:
  case klee::Expr::SRem:
  case klee::Expr::Shl:
  case klee::Expr::LShr:
  case klee::Expr::AShr:
    return false;
  default:
    break;
  }

  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    if (!is_plain_test(expr->getKid(i))) {
      return false;
    }
  }

  return true;
}

// A stateful ALU compares twice: here, at most once the cell with a constant or a field, and at
// most once a value that is ready before the register.
bool condition_fits_register_action(const TNA &tna, klee::ref<klee::Expr> condition, const symbol_t &cell) {
  u32 cell_terms    = 0;
  u32 outside_terms = 0;

  for (klee::ref<klee::Expr> term : LibCore::get_and_or_operands(condition)) {
    if (symbol_t::get_symbols_names(term).count(cell.name)) {
      cell_terms++;
      if (!tna.is_simple_register_conditional_expr({term}, cell)) {
        return false;
      }
    } else {
      outside_terms++;
      if (!tna.is_simple_conditional_expr(term) || !is_plain_test(term)) {
        return false;
      }
    }
  }

  return cell_terms == 1 && outside_terms <= 1;
}

// What a side writes back: the cell plus an amount, or a value, neither of which may need the
// cell or anything computed after the borrow.
bool write_fits_register_action(const Call *vector_borrow, klee::ref<klee::Expr> write_value, klee::ref<klee::Expr> read_value,
                                const symbol_t &cell) {
  klee::ref<klee::Expr> operand = write_value;
  if (std::optional<klee::ref<klee::Expr>> delta = LibCore::get_increment_delta(read_value, write_value)) {
    operand = *delta;
  }

  if (!TofinoModuleFactory::expr_is_materializable(operand)) {
    return false;
  }

  const LibCore::Symbols available = vector_borrow->get_prev_symbols();
  for (const std::string &name : symbol_t::get_symbols_names(operand)) {
    if (name == cell.name || !available.has(name)) {
      return false;
    }
  }

  return true;
}

bool is_whole_field(klee::ref<klee::Expr> expr, const std::string &array, bool &high) {
  if (expr->getWidth() != PAIRED_FIELD_BITS) {
    return false;
  }
  std::function<bool(klee::ref<klee::Expr>)> only_reads = [&](klee::ref<klee::Expr> e) {
    if (e->getKind() == klee::Expr::Read) {
      return true;
    }
    if (e->getKind() != klee::Expr::Concat) {
      return false;
    }
    return only_reads(e->getKid(0)) && only_reads(e->getKid(1));
  };
  if (!only_reads(expr)) {
    return false;
  }
  std::set<u64> bytes;
  for (const LibCore::symbolic_read_t &read : LibCore::get_unique_symbolic_reads(expr, array)) {
    bytes.insert(read.byte);
  }
  if (bytes == std::set<u64>{0, 1, 2, 3}) {
    high = false;
    return true;
  }
  if (bytes == std::set<u64>{4, 5, 6, 7}) {
    high = true;
    return true;
  }
  return false;
}

// What a register takes as an input: nothing of the cell, all of it known where the cell is
// borrowed, and a value an action can hand over.
bool is_register_input(const Call *vector_borrow, klee::ref<klee::Expr> expr, const std::string &array) {
  if (LibCore::expr_reads_symbol(expr, array) || !TofinoModuleFactory::expr_is_materializable(expr)) {
    return false;
  }
  return VectorRegisterLookupFactory::known_before_borrow(vector_borrow, expr).has_value();
}

// A test a stateful ALU makes of one field: the field (or its distance to an input, either way
// around) against a constant, or the field against an input.
std::optional<pair_t::test_t> field_test(const Call *vector_borrow, klee::ref<klee::Expr> term, const std::string &array) {
  pair_t::test_t test;
  test.expr = term;

  klee::ref<klee::Expr> comparison = LibCore::strip_negations(term);
  if (comparison->getNumKids() != 2) {
    return {};
  }
  klee::ref<klee::Expr> lhs = comparison->getKid(0);
  klee::ref<klee::Expr> rhs = comparison->getKid(1);

  switch (comparison->getKind()) {
  case klee::Expr::Eq:
  case klee::Expr::Ne: {
    const bool field_on_lhs = is_whole_field(lhs, array, test.high);
    if (!field_on_lhs && !is_whole_field(rhs, array, test.high)) {
      return {};
    }
    test.field                  = field_on_lhs ? lhs : rhs;
    klee::ref<klee::Expr> other = field_on_lhs ? rhs : lhs;
    if (!LibCore::is_constant(other)) {
      if (!is_register_input(vector_borrow, other, array)) {
        return {};
      }
      test.operand = other;
    }
    return test;
  }
  case klee::Expr::Ult:
  case klee::Expr::Ule:
  case klee::Expr::Ugt:
  case klee::Expr::Uge: {
    const bool constant_on_rhs = LibCore::is_constant(rhs);
    if (!constant_on_rhs && !LibCore::is_constant(lhs)) {
      return {};
    }
    klee::ref<klee::Expr> compared = constant_on_rhs ? lhs : rhs;
    if (is_whole_field(compared, array, test.high)) {
      test.field = compared;
      return test;
    }
    if (compared->getKind() != klee::Expr::Sub) {
      return {};
    }
    const bool field_first = is_whole_field(compared->getKid(0), array, test.high);
    if (!field_first && !is_whole_field(compared->getKid(1), array, test.high)) {
      return {};
    }
    test.field                  = compared->getKid(field_first ? 0 : 1);
    klee::ref<klee::Expr> other = compared->getKid(field_first ? 1 : 0);
    if (!is_register_input(vector_borrow, other, array)) {
      return {};
    }
    test.operand = other;
    return test;
  }
  default:
    return {};
  }
}

klee::ref<klee::Expr> find_or_add_operand(const Call *vector_borrow, klee::ref<klee::Expr> expr, std::vector<klee::ref<klee::Expr>> &operands) {
  klee::ref<klee::Expr> computed = VectorRegisterLookupFactory::expand_computed_values(vector_borrow, expr);
  for (klee::ref<klee::Expr> operand : operands) {
    if (solver_toolbox.are_exprs_always_equal(VectorRegisterLookupFactory::expand_computed_values(vector_borrow, operand), computed)) {
      return operand;
    }
  }
  operands.push_back(expr);
  return expr;
}

bool reads_cell_beyond_tests(const pattern_t &pattern, const pair_t &pair, const std::string &array) {
  klee::ref<klee::Expr> holds = solver_toolbox.exprBuilder->True();
  bool reads                  = false;
  pattern.branch->visit_nodes([&](const BDDNode *n) {
    if (n->get_type() == BDDNodeType::Branch) {
      klee::ref<klee::Expr> condition = dynamic_cast<const Branch *>(n)->get_condition();
      for (const pair_t::test_t &test : pair.tests) {
        condition = LibCore::substitute_expr(condition, test.expr, holds);
      }
      reads |= LibCore::expr_reads_symbol(condition, array);
    } else if (n->get_type() == BDDNodeType::Call && n != pattern.return_on_true && n != pattern.return_on_false) {
      const call_t &call = dynamic_cast<const Call *>(n)->get_call();
      for (const auto &[name, arg] : call.args) {
        reads |=
            LibCore::expr_reads_symbol(arg.expr, array) || LibCore::expr_reads_symbol(arg.in, array) || LibCore::expr_reads_symbol(arg.out, array);
      }
    }
    return reads ? BDDNodeVisitAction::Stop : BDDNodeVisitAction::Continue;
  });
  return reads;
}

// The cell as one paired entry: the condition is two tests, one per field, one side writes both
// fields with values the register can take as inputs, and the other side leaves the cell alone.
bool is_pair_pattern(const Context &ctx, const Call *vector_borrow, pattern_t &pattern, klee::ref<klee::Expr> read_value, const std::string &array) {
  const bool writes_on_true  = !solver_toolbox.are_exprs_always_equal(read_value, pattern.write_on_true);
  const bool writes_on_false = !solver_toolbox.are_exprs_always_equal(read_value, pattern.write_on_false);
  if (writes_on_true == writes_on_false || read_value->getWidth() != 2 * PAIRED_FIELD_BITS) {
    return false;
  }

  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  pattern.condition               = tofino_ctx->substituted(pattern.branch->get_condition());
  if (pattern.condition->getKind() != klee::Expr::And && pattern.condition->getKind() != klee::Expr::Or) {
    return false;
  }

  pair_t pair;
  for (unsigned i = 0; i < 2; i++) {
    const std::optional<pair_t::test_t> test = field_test(vector_borrow, pattern.condition->getKid(i), array);
    if (!test) {
      return false;
    }
    pair.tests[i] = *test;
    if (!test->operand.isNull()) {
      pair.tests[i].operand = find_or_add_operand(vector_borrow, test->operand, pair.operands);
    }
  }
  if (pair.tests[0].high == pair.tests[1].high) {
    return false;
  }

  pair.written_if_condition_holds = writes_on_true;
  klee::ref<klee::Expr> written   = writes_on_true ? pattern.write_on_true : pattern.write_on_false;
  for (unsigned field = 0; field < 2; field++) {
    klee::ref<klee::Expr> value = solver_toolbox.exprBuilder->Extract(written, field * PAIRED_FIELD_BITS, PAIRED_FIELD_BITS);
    if (LibCore::is_constant(value)) {
      pair.written[field] = value;
    } else if (is_register_input(vector_borrow, value, array)) {
      pair.written[field] = find_or_add_operand(vector_borrow, value, pair.operands);
    } else {
      return false;
    }
  }

  // A stateful ALU takes two inputs.
  if (pair.operands.size() > 2) {
    return false;
  }

  pair.cell_read_beyond_tests = reads_cell_beyond_tests(pattern, pair, array);
  if (pair.cell_read_beyond_tests && !TofinoModuleFactory::fits_register_action_outputs(ctx, PAIRED_CELL_READ_REGISTER_ACTION_OUTPUTS)) {
    return false;
  }
  pattern.data.paired = true;
  pattern.pair        = pair;
  return true;
}

bool is_pattern(const EP *ep, const Context &ctx, const BDDNode *node, pattern_t &pattern) {
  if (node->get_type() != BDDNodeType::Call) {
    return false;
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  const call_t &call        = vector_borrow->get_call();

  if (call.function_name != "vector_borrow") {
    return false;
  }

  if (!vector_borrow->get_next() || vector_borrow->get_next()->get_type() != BDDNodeType::Branch) {
    return false;
  }
  pattern.branch = dynamic_cast<const Branch *>(vector_borrow->get_next());

  // Each side of the branch starts by returning the cell, and nothing else returns it.
  const std::vector<const Call *> vector_returns = vector_borrow->get_vector_returns_from_borrow();
  if (vector_returns.size() != 2) {
    return false;
  }
  for (const Call *vector_return : vector_returns) {
    if (vector_return == pattern.branch->get_on_true()) {
      pattern.return_on_true = vector_return;
    } else if (vector_return == pattern.branch->get_on_false()) {
      pattern.return_on_false = vector_return;
    } else {
      return false;
    }
  }

  const addr_t obj                 = expr_addr_to_obj_addr(call.args.at("vector").expr);
  klee::ref<klee::Expr> read_value = call.extra_vars.at("borrowed_cell").second;
  const symbol_t &cell             = vector_borrow->get_local_symbol("vector_data");

  pattern.write_on_true  = pattern.return_on_true->get_call().args.at("value").in;
  pattern.write_on_false = pattern.return_on_false->get_call().args.at("value").in;

  pattern.data = {
      .obj         = obj,
      .capacity    = static_cast<u32>(ctx.get_vector_config(obj).capacity),
      .index       = call.args.at("index").expr,
      .value       = read_value,
      .write_value = pattern.write_on_true,
      .actions     = {RegisterActionType::Read, RegisterActionType::Write},
  };

  // A side that hands the cell back untouched: a paired entry, or else a conditional write,
  // which has its own modules.
  if (solver_toolbox.are_exprs_always_equal(read_value, pattern.write_on_true) ||
      solver_toolbox.are_exprs_always_equal(read_value, pattern.write_on_false)) {
    return is_pair_pattern(ctx, vector_borrow, pattern, read_value, cell.name);
  }

  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  pattern.condition               = simplify_conditional(tofino_ctx->substituted(pattern.branch->get_condition()));

  if (!condition_fits_register_action(TofinoModuleFactory::get_tna(ep), pattern.condition, cell)) {
    return false;
  }

  return write_fits_register_action(vector_borrow, pattern.write_on_true, read_value, cell) &&
         write_fits_register_action(vector_borrow, pattern.write_on_false, read_value, cell);
}

std::unique_ptr<BDD> rebuild_bdd(const EP *ep, const pattern_t &pattern, const BDDNode *&new_next_node) {
  std::unique_ptr<BDD> new_bdd = std::make_unique<BDD>(*ep->get_bdd());

  new_bdd->delete_non_branch(pattern.return_on_true->get_id());
  new_bdd->delete_non_branch(pattern.return_on_false->get_id());
  new_next_node = new_bdd->get_node_by_id(pattern.branch->get_id());

  return new_bdd;
}

void mark_merged_writes_as_processed(EP *ep, const pattern_t &pattern) {
  ep->get_mutable_meta().processed_nodes.insert(pattern.return_on_true->get_id());
  ep->get_mutable_meta().processed_nodes.insert(pattern.return_on_false->get_id());
}

} // namespace

bool VectorRegisterConditionalUpdateFactory::matches_pattern(const EP *ep, const BDDNode *node) {
  pattern_t pattern;
  return is_pattern(ep, ep->get_ctx(), node, pattern);
}

std::optional<spec_impl_t> VectorRegisterConditionalUpdateFactory::speculate(const EP *ep, const BDDNode *node,
                                                                             const speculations_t &speculations) const {
  pattern_t pattern;
  if (!is_pattern(ep, speculations.ctx, node, pattern)) {
    return {};
  }

  if (!speculations.ctx.can_impl_ds(pattern.data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  if (!can_build_or_reuse_vector_register(ep, vector_borrow, pattern.data)) {
    return {};
  }

  if (was_ds_already_used(ep->get_leaf_ep_node_from_bdd_node(node), speculations, node, pattern.data.obj, DSImpl::Tofino_VectorRegister,
                          build_vector_register_id(pattern.data.obj))) {
    return {};
  }

  Context new_ctx = speculations.ctx;
  new_ctx.save_ds_impl(node->get_id(), pattern.data.obj, DSImpl::Tofino_VectorRegister);

  spec_impl_t spec_impl(decide(ep, node), new_ctx);
  spec_impl.skip.insert(pattern.return_on_true->get_id());
  spec_impl.skip.insert(pattern.return_on_false->get_id());

  return spec_impl;
}

std::vector<impl_t> VectorRegisterConditionalUpdateFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  pattern_t pattern;
  if (!is_pattern(ep, ep->get_ctx(), node, pattern)) {
    return {};
  }

  if (!ep->get_ctx().can_impl_ds(pattern.data.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  VectorRegister *vector_register = build_or_reuse_vector_register(new_ep.get(), vector_borrow, pattern.data);
  if (!vector_register) {
    return {};
  }

  const EPNode *ep_node_leaf = ep->get_active_leaf().node;
  if (ep_node_leaf && was_ds_already_used(ep_node_leaf, vector_register->id)) {
    return {};
  }

  const BDDNode *new_next_node;
  std::unique_ptr<BDD> new_bdd = rebuild_bdd(new_ep.get(), pattern, new_next_node);

  vector_register->add_register_action(RegisterActionType::ReadConditionalWrite);

  if (pattern.pair) {
    // The tests stay in the BDD as they are (the profile is matched by its conditions): the Ifs
    // reading them substitute the flags (TofinoContext::substituted).
    // A symbol is known by its name: one per test of this borrow.
    for (size_t i = 0; i < pattern.pair->tests.size(); i++) {
      pair_t::test_t &test = pattern.pair->tests[i];
      const symbol_t flag  = symbol_manager->create_symbol("vector_test_" + std::to_string(i) + "__" + std::to_string(node->get_id()), 8);
      test.flag            = flag.expr;
      dynamic_cast<Call *>(new_bdd->get_mutable_node_by_id(node->get_id()))->add_local_symbol(flag);
      get_mutable_tofino_ctx(new_ep.get())
          ->substitute_in_conditions(test.expr, solver_toolbox.exprBuilder->Eq(flag.expr, solver_toolbox.exprBuilder->Constant(1, 8)));
    }
  }

  Module *module  = new VectorRegisterConditionalUpdate(node, vector_register->id, pattern.data.obj, pattern.data.index, pattern.data.value,
                                                        pattern.condition, pattern.write_on_true, pattern.write_on_false, pattern.pair);
  EPNode *ep_node = new EPNode(module);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), pattern.data.obj, DSImpl::Tofino_VectorRegister);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, pattern.data.obj, vector_register);
  if (pattern.pair) {
    std::unordered_set<DS_ID> registers;
    for (const Register &reg : vector_register->regs) {
      registers.insert(reg.id);
    }
    if (!tofino_ctx->place_step(VectorRegisterConditionalUpdate::build_decode_step_id(node), FLAG_BITS, registers)) {
      delete ep_node;
      return {};
    }
  }

  const EPLeaf leaf(ep_node, new_next_node);
  new_ep->process_leaf(ep_node, {leaf});
  mark_merged_writes_as_processed(new_ep.get(), pattern);

  new_ep->replace_bdd(std::move(new_bdd));

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> VectorRegisterConditionalUpdateFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  // A replayed decision was validated when it was first taken: only the pieces are rebuilt here.
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *vector_borrow = dynamic_cast<const Call *>(node);
  const call_t &call        = vector_borrow->get_call();
  if (call.function_name != "vector_borrow" || !vector_borrow->get_next() || vector_borrow->get_next()->get_type() != BDDNodeType::Branch) {
    return {};
  }

  const Branch *branch                           = dynamic_cast<const Branch *>(vector_borrow->get_next());
  const std::vector<const Call *> vector_returns = vector_borrow->get_vector_returns_from_borrow();
  if (vector_returns.size() != 2) {
    return {};
  }

  const Call *return_on_true  = vector_returns[0] == branch->get_on_true() ? vector_returns[0] : vector_returns[1];
  const Call *return_on_false = vector_returns[0] == branch->get_on_true() ? vector_returns[1] : vector_returns[0];
  if (return_on_true != branch->get_on_true() || return_on_false != branch->get_on_false()) {
    return {};
  }

  const addr_t obj = expr_addr_to_obj_addr(call.args.at("vector").expr);
  if (!ctx.check_ds_impl(obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  klee::ref<klee::Expr> read_value = call.extra_vars.at("borrowed_cell").second;

  pattern_t pattern;
  pattern.branch          = branch;
  pattern.return_on_true  = return_on_true;
  pattern.return_on_false = return_on_false;
  pattern.write_on_true   = return_on_true->get_call().args.at("value").in;
  pattern.write_on_false  = return_on_false->get_call().args.at("value").in;
  pattern.data.capacity   = static_cast<u32>(ctx.get_vector_config(obj).capacity);

  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  klee::ref<klee::Expr> condition = simplify_conditional(tofino_ctx->substituted(branch->get_condition()));
  if (is_pair_pattern(ctx, vector_borrow, pattern, read_value, vector_borrow->get_local_symbol("vector_data").name)) {
    condition = pattern.condition;
  }

  return std::make_unique<VectorRegisterConditionalUpdate>(node, build_vector_register_id(obj), obj, call.args.at("index").expr, read_value,
                                                           condition, pattern.write_on_true, pattern.write_on_false, pattern.pair);
}

} // namespace Tofino
} // namespace LibSynapse
