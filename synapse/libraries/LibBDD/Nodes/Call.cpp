#include <LibBDD/Nodes/Call.h>
#include <LibBDD/Functions.h>
#include <LibBDD/Nodes/Branch.h>
#include <LibBDD/Nodes/NodeManager.h>
#include <LibCore/Expr.h>
#include <LibCore/Solver.h>
#include <LibCore/Debug.h>

#include <cassert>
#include <functional>

namespace LibBDD {

using LibCore::concat_exprs;
using LibCore::expr_addr_to_obj_addr;
using LibCore::expr_group_t;
using LibCore::expr_groups_t;
using LibCore::expr_to_string;
using LibCore::get_expr_groups;
using LibCore::simplify;
using LibCore::solver_toolbox;

BDDNode *Call::clone(BDDNodeManager &manager, bool recursive) const {
  Call *clone;

  if (recursive && next) {
    BDDNode *next_clone = next->clone(manager, true);
    clone               = new Call(id, next_clone, nullptr, symbol_manager, call, generated_symbols);
    next_clone->set_prev(clone);
  } else {
    clone = new Call(id, symbol_manager, call, generated_symbols);
  }

  manager.add_node(clone);
  return clone;
}

std::string Call::dump(bool one_liner, bool id_name_only) const {
  std::stringstream ss;
  ss << id << ":";
  ss << call.function_name;

  if (id_name_only) {
    return ss.str();
  }

  ss << "(";

  bool first = true;
  for (auto &arg : call.args) {
    if (!first)
      ss << ", ";
    ss << arg.first << ":";
    ss << expr_to_string(arg.second.expr, one_liner);
    if (!arg.second.in.isNull() || !arg.second.out.isNull()) {
      ss << "[";
    }
    if (!arg.second.in.isNull()) {
      ss << expr_to_string(arg.second.in, one_liner);
    }
    if (!arg.second.out.isNull()) {
      ss << " -> ";
      ss << expr_to_string(arg.second.out, one_liner);
    }
    if (!arg.second.in.isNull() || !arg.second.out.isNull()) {
      ss << "]";
    }
    first = false;
  }
  ss << ")";
  return ss.str();
}

const Symbols &Call::get_local_symbols() const { return generated_symbols; }

symbol_t Call::get_local_symbol(const std::string &base) const {
  assert(!base.empty() && "Empty base");
  assert(!generated_symbols.empty() && "No symbols");

  const Symbols filtered = generated_symbols.filter_by_base(base);

  assert_or_panic(!filtered.empty(), "Symbol not found");
  assert_or_panic(filtered.size() == 1, "Multiple symbols found");

  return filtered.get().front();
}

bool Call::has_local_symbol(const std::string &base) const { return !generated_symbols.filter_by_base(base).empty(); }

bool Call::is_vector_read() const {
  const Call *vector_borrow = nullptr;
  std::vector<const Call *> vector_returns;

  if (call.function_name == "vector_borrow") {
    vector_borrow  = this;
    vector_returns = get_vector_returns_from_borrow();
  } else if (call.function_name == "vector_return") {
    vector_borrow  = get_vector_borrow_from_return();
    vector_returns = {this};
  } else {
    return false;
  }

  assert(vector_borrow && "Vector borrow not found");

  if (vector_returns.empty()) {
    return true;
  }

  for (const Call *vector_return : vector_returns) {
    const call_t &vb = vector_borrow->get_call();
    const call_t &vr = vector_return->get_call();

    klee::ref<klee::Expr> vb_value = vb.extra_vars.at("borrowed_cell").second;
    klee::ref<klee::Expr> vr_value = vr.args.at("value").in;

    if (!solver_toolbox.are_exprs_always_equal(vb_value, vr_value)) {
      return false;
    }
  }

  return true;
}

bool Call::is_vector_write() const {
  const Call *vector_borrow = nullptr;
  std::vector<const Call *> vector_returns;

  if (call.function_name == "vector_borrow") {
    vector_borrow  = this;
    vector_returns = get_vector_returns_from_borrow();
  } else if (call.function_name == "vector_return") {
    vector_borrow  = get_vector_borrow_from_return();
    vector_returns = {this};
  } else {
    return false;
  }

  assert(vector_borrow && "Vector borrow not found");

  if (vector_returns.empty()) {
    return true;
  }

  for (const Call *vector_return : vector_returns) {
    const call_t &vb = vector_borrow->get_call();
    const call_t &vr = vector_return->get_call();

    klee::ref<klee::Expr> vb_value = vb.extra_vars.at("borrowed_cell").second;
    klee::ref<klee::Expr> vr_value = vr.args.at("value").in;

    if (solver_toolbox.are_exprs_always_equal(vb_value, vr_value)) {
      return false;
    }
  }

  return true;
}

std::vector<const Call *> Call::get_vector_returns_from_borrow() const {
  std::vector<const Call *> vector_returns;

  if (call.function_name != "vector_borrow") {
    return vector_returns;
  }

  const addr_t vector         = expr_addr_to_obj_addr(call.args.at("vector").expr);
  klee::ref<klee::Expr> index = call.args.at("index").expr;

  // The first return of the cell on each path: a later one hands back a later borrow.
  visit_nodes([&](const BDDNode *node) {
    if (node == this || node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *vector_return = dynamic_cast<const Call *>(node);
    const call_t &vr          = vector_return->get_call();
    if (vr.function_name != "vector_return") {
      return BDDNodeVisitAction::Continue;
    }

    addr_t vr_vector               = expr_addr_to_obj_addr(vr.args.at("vector").expr);
    klee::ref<klee::Expr> vr_index = vr.args.at("index").expr;
    if (vr_vector != vector || !solver_toolbox.are_exprs_always_equal(vr_index, index)) {
      return BDDNodeVisitAction::Continue;
    }

    vector_returns.push_back(vector_return);
    return BDDNodeVisitAction::SkipChildren;
  });

  return vector_returns;
}

const Call *Call::get_vector_borrow_from_return() const {
  if (call.function_name != "vector_return") {
    return nullptr;
  }

  addr_t vector               = expr_addr_to_obj_addr(call.args.at("vector").expr);
  klee::ref<klee::Expr> index = call.args.at("index").expr;

  const Call *target_vector_borrow = nullptr;

  for (const Call *vector_borrow : get_prev_functions({"vector_borrow"})) {
    const call_t &vb               = vector_borrow->get_call();
    addr_t vb_vector               = expr_addr_to_obj_addr(vb.args.at("vector").expr);
    klee::ref<klee::Expr> vb_index = vb.args.at("index").expr;

    if (vb_vector == vector && solver_toolbox.are_exprs_always_equal(vb_index, index)) {
      assert(!target_vector_borrow && "Multiple vector_borrows for the same vector_return");
      target_vector_borrow = vector_borrow;
    }
  }

  return target_vector_borrow;
}

bool Call::is_vector_borrow_value_ignored() const {
  if (call.function_name != "vector_borrow") {
    return false;
  }

  if (!next) {
    return true;
  }

  return get_vector_borrow_value_future_usage() == 0;
}

bool Call::is_vector_borrow_value_tested_before_return() const {
  if (call.function_name != "vector_borrow" || next == nullptr) {
    return false;
  }

  const symbol_t value                           = get_local_symbol("vector_data");
  const std::vector<const Call *> vector_returns = get_vector_returns_from_borrow();

  bool tested = false;
  next->visit_nodes([&value, &vector_returns, &tested](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Branch || !node->get_used_symbols().has(value.name)) {
      return BDDNodeVisitAction::Continue;
    }

    for (const Call *vector_return : vector_returns) {
      // is_reachable walks backwards: the return is still ahead iff the branch is one of its ancestors.
      if (vector_return->is_reachable(node->get_id())) {
        tested = true;
        return BDDNodeVisitAction::Stop;
      }
    }

    return BDDNodeVisitAction::Continue;
  });

  return tested;
}

bool Call::is_vector_borrow_value_stored_on_path_of(const Call *vector_return, bool return_adds_atomically) const {
  std::unordered_set<std::string> derived_symbols{get_local_symbol("vector_data").name};

  const auto is_derived = [&derived_symbols](klee::ref<klee::Expr> expr) {
    if (expr.isNull()) {
      return false;
    }
    const std::unordered_set<std::string> symbols = symbol_t::get_symbols_names(expr);
    return std::any_of(symbols.begin(), symbols.end(), [&](const std::string &symbol) { return derived_symbols.contains(symbol); });
  };

  const auto stores_derived_value = [&](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return false;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &future  = call_node->get_call();

    if (future.function_name == "vector_return") {
      if (call_node->is_vector_read()) {
        return false;
      }
      // An atomic add reads the cell itself, not what the borrow read.
      klee::ref<klee::Expr> written                    = future.args.at("value").in;
      const std::optional<klee::ref<klee::Expr>> delta = call_node == vector_return && return_adds_atomically
                                                             ? LibCore::get_increment_delta(call.extra_vars.at("borrowed_cell").second, written)
                                                             : std::nullopt;
      return is_derived(delta.value_or(written)) || is_derived(future.args.at("index").expr);
    }

    const bool uses_derived_value = std::any_of(future.args.begin(), future.args.end(),
                                                [&](const auto &arg) { return is_derived(arg.second.expr) || is_derived(arg.second.in); });
    if (!uses_derived_value) {
      return false;
    }

    for (const symbol_t &symbol : call_node->get_local_symbols().get()) {
      derived_symbols.insert(symbol.name);
    }

    return get_function(future.function_name).state_effect == StateEffect::Stores;
  };

  std::vector<const BDDNode *> nodes_before_return;
  for (const BDDNode *node = vector_return; node != this; node = node->get_prev()) {
    assert(node && "The borrow does not precede the return");
    nodes_before_return.push_back(node);
  }

  if (std::any_of(nodes_before_return.rbegin(), nodes_before_return.rend(), stores_derived_value)) {
    return true;
  }

  bool stored = false;
  if (vector_return->get_next()) {
    vector_return->get_next()->visit_nodes([&](const BDDNode *node) {
      stored = stores_derived_value(node);
      return stored ? BDDNodeVisitAction::Stop : BDDNodeVisitAction::Continue;
    });
  }
  return stored;
}

u32 Call::get_vector_borrow_value_future_usage() const {
  u32 total_usage = 0;

  if (call.function_name != "vector_borrow" || next == nullptr) {
    return total_usage;
  }

  const symbol_t value = get_local_symbol("vector_data");
  const addr_t vector  = expr_addr_to_obj_addr(call.args.at("vector").expr);

  next->visit_nodes([&value, &total_usage, vector](const BDDNode *node) {
    if (node->get_type() == BDDNodeType::Call) {
      const Call *call_node     = dynamic_cast<const Call *>(node);
      const call_t &future_call = call_node->get_call();

      if (future_call.function_name == "vector_return") {
        const addr_t vb_vector = expr_addr_to_obj_addr(future_call.args.at("vector").expr);

        if (vb_vector == vector) {
          return BDDNodeVisitAction::Continue;
        }
      }
    }

    for (const symbol_t &symbol : node->get_used_symbols().get()) {
      if (symbol.name == value.name) {
        total_usage++;
        break;
      }
    }

    return BDDNodeVisitAction::Continue;
  });

  return total_usage;
}

bool Call::is_vector_return_without_modifications() const { return call.function_name == "vector_return" && is_vector_read(); }

namespace {

bool is_any_expr_in_subtree(const BDDNode *node, const std::function<bool(klee::ref<klee::Expr>)> &matches) {
  bool found = false;
  node->visit_nodes([&](const BDDNode *visited) {
    if (visited->get_type() == BDDNodeType::Call) {
      for (const auto &[name, arg] : dynamic_cast<const Call *>(visited)->get_call().args) {
        found |= (!arg.expr.isNull() && matches(arg.expr)) || (!arg.in.isNull() && matches(arg.in));
      }
    } else if (visited->get_type() == BDDNodeType::Branch) {
      found |= matches(dynamic_cast<const Branch *>(visited)->get_condition());
    }
    return found ? BDDNodeVisitAction::Stop : BDDNodeVisitAction::Continue;
  });
  return found;
}

} // namespace

bool Call::is_written_vector_value_read_after_return() const {
  if (call.function_name != "vector_return" || !next) {
    return false;
  }

  klee::ref<klee::Expr> written = call.args.at("value").in;
  if (LibCore::is_constant(written)) {
    return false;
  }

  return is_any_expr_in_subtree(next, [&](klee::ref<klee::Expr> expr) { return LibCore::has_subexpr_equal_to(expr, written); });
}

bool Call::is_old_vector_value_read_after_return() const {
  if (call.function_name != "vector_return" || !next) {
    return false;
  }

  const Call *vector_borrow = get_vector_borrow_from_return();
  if (!vector_borrow) {
    return false;
  }

  const std::string old_value   = vector_borrow->get_local_symbol("vector_data").name;
  klee::ref<klee::Expr> written = call.args.at("value").in;
  return is_any_expr_in_subtree(
      next, [&](klee::ref<klee::Expr> expr) { return LibCore::expr_reads_symbol(expr, old_value) && !LibCore::has_subexpr_equal_to(expr, written); });
}

branch_direction_t Call::get_map_get_success_check() const {
  branch_direction_t success_check;

  if (call.function_name != "map_get") {
    return success_check;
  }

  klee::ref<klee::Expr> key       = call.args.at("key").in;
  const symbol_t map_has_this_key = get_local_symbol("map_has_this_key");

  klee::ref<klee::Expr> key_not_found_cond =
      solver_toolbox.exprBuilder->Eq(map_has_this_key.expr, solver_toolbox.exprBuilder->Constant(0, map_has_this_key.expr->getWidth()));

  visit_nodes([&success_check, key_not_found_cond](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Branch) {
      return BDDNodeVisitAction::Continue;
    }

    const Branch *branch            = dynamic_cast<const Branch *>(node);
    klee::ref<klee::Expr> condition = branch->get_condition();

    const bool is_key_not_found_cond     = solver_toolbox.are_exprs_always_equal(condition, key_not_found_cond);
    const bool is_not_key_not_found_cond = solver_toolbox.are_exprs_always_equal(solver_toolbox.exprBuilder->Not(condition), key_not_found_cond);

    if (!is_key_not_found_cond && !is_not_key_not_found_cond) {
      return BDDNodeVisitAction::Continue;
    }

    success_check.branch    = branch;
    success_check.direction = !is_key_not_found_cond;

    return BDDNodeVisitAction::Stop;
  });

  return success_check;
}

bool Call::is_hdr_parse_with_var_len() const {
  if (call.function_name != "packet_borrow_next_chunk") {
    return false;
  }

  klee::ref<klee::Expr> length = call.args.at("length").expr;
  return length->getKind() != klee::Expr::Kind::Constant;
}

bool Call::are_map_read_write_counterparts(const Call *map_get, const Call *map_put) {
  const call_t &get = map_get->get_call();
  const call_t &put = map_put->get_call();

  if (get.function_name != "map_get" || put.function_name != "map_put") {
    return false;
  }

  klee::ref<klee::Expr> get_obj_expr = get.args.at("map").expr;
  klee::ref<klee::Expr> put_obj_expr = put.args.at("map").expr;

  addr_t get_obj = expr_addr_to_obj_addr(get_obj_expr);
  addr_t put_obj = expr_addr_to_obj_addr(put_obj_expr);

  if (get_obj != put_obj) {
    return false;
  }

  klee::ref<klee::Expr> get_key = get.args.at("key").in;
  klee::ref<klee::Expr> put_key = put.args.at("key").in;

  if (!solver_toolbox.are_exprs_always_equal(get_key, put_key)) {
    return false;
  }

  return true;
}

const Call *Call::packet_borrow_from_return() const {
  assert(call.function_name == "packet_return_chunk" && "Unexpected function");

  klee::ref<klee::Expr> chunk_returned = call.args.at("the_chunk").in;

  const std::list<const Call *> prev_borrows_and_returns = get_prev_functions({"packet_borrow_next_chunk", "packet_return_chunk"});

  const Call *target_borrow = nullptr;
  int pending_borrows       = 0;

  for (auto rev_it = prev_borrows_and_returns.rbegin(); rev_it != prev_borrows_and_returns.rend(); ++rev_it) {
    const Call *prev_call = *rev_it;

    if (prev_call->get_call().function_name == "packet_return_chunk") {
      pending_borrows++;
      continue;
    } else if (pending_borrows == 0) {
      target_borrow = prev_call;
      break;
    } else {
      pending_borrows--;
    }
  }

  assert_or_panic(target_borrow != nullptr, "No matching packet_borrow_next_chunk found for node %s", dump(true).c_str());
  return target_borrow;
}

klee::ref<klee::Expr> Call::get_obj() const {
  const std::set<std::string> in_obj_candidates  = {"map", "vector", "tb", "chain", "cht", "cms", "lpm", "cache", "tree"};
  const std::set<std::string> out_obj_candidates = {"map_out", "vector_out", "tb_out", "chain_out", "cms_out", "lpm_out", "cache_out", "tree_out"};

  for (const std::string &obj_candidate : in_obj_candidates) {
    if (call.args.find(obj_candidate) != call.args.end()) {
      return call.args.at(obj_candidate).expr;
    }
  }

  for (const std::string &obj_candidate : out_obj_candidates) {
    if (call.args.find(obj_candidate) != call.args.end()) {
      return call.args.at(obj_candidate).out;
    }
  }

  return nullptr;
}

bool Call::guess_header_fields_from_packet_borrow(expr_struct_t &header) const {
  if (call.function_name != "packet_borrow_next_chunk") {
    return false;
  }

  klee::ref<klee::Expr> expr = call.extra_vars.at("the_chunk").second;

  return guess_struct_fields_from_expr(expr, header);
}

bool Call::guess_value_fields_from_vector_borrow(expr_struct_t &value_struct) const {
  if (call.function_name != "vector_borrow") {
    return false;
  }

  klee::ref<klee::Expr> expr = call.extra_vars.at("borrowed_cell").second;

  return guess_struct_fields_from_expr(expr, value_struct, pieces_written_to_vector_cell());
}

// A cell the program only writes has no reads to tell its fields apart: its fields are then the
// pieces it is written with, e.g. a key copied from several headers keeps each header's bytes
// together. Empty unless every write is assembled from whole bytes that cover the cell.
std::vector<Call::byte_range_t> Call::pieces_written_to_vector_cell() const {
  klee::ref<klee::Expr> cell = call.extra_vars.at("borrowed_cell").second;
  const bytes_t cell_size    = cell->getWidth() / 8;

  std::vector<byte_range_t> pieces;
  for (const Call *vector_return : get_vector_returns_from_borrow()) {
    klee::ref<klee::Expr> written = vector_return->get_call().args.at("value").in;
    if (written.isNull() || written->getWidth() != cell->getWidth() || solver_toolbox.are_exprs_always_equal(written, cell)) {
      continue;
    }

    // The groups run from the most significant byte down.
    std::vector<byte_range_t> write_pieces;
    bytes_t covered = 0;
    std::optional<expr_group_t> previous_byte;
    for (const expr_group_t &group : LibCore::get_expr_groups(written)) {
      const bool is_byte = group.has_symbol && group.size == 1;
      if (is_byte && previous_byte && previous_byte->symbol == group.symbol && previous_byte->offset + 1 == group.offset) {
        write_pieces.back().size++;
      } else {
        write_pieces.push_back({0, group.size});
      }
      previous_byte = is_byte ? std::optional<expr_group_t>(group) : std::nullopt;
      covered += group.size;
    }
    if (covered != cell_size) {
      return {};
    }
    bytes_t offset = cell_size;
    for (byte_range_t &piece : write_pieces) {
      offset -= piece.size;
      piece.offset = offset;
    }
    pieces.insert(pieces.end(), write_pieces.begin(), write_pieces.end());
  }

  return pieces;
}

bool Call::guess_struct_fields_from_expr(klee::ref<klee::Expr> expr, expr_struct_t &expr_struct,
                                         const std::vector<byte_range_t> &fallback_fields) const {
  if (next == nullptr) {
    return false;
  }

  expr_struct.expr = expr;

  const std::vector<expr_group_t> groups = LibCore::get_expr_groups(expr);
  assert(groups.size() == 1 && "Multiple groups found on a single header");
  assert(groups[0].has_symbol && "No symbol found");

  const std::string &target_symbol = groups[0].symbol;
  const bytes_t expr_offset        = groups[0].offset;
  const bytes_t expr_size          = groups[0].size;

  struct field_candidate_t {
    bytes_t offset;
    bytes_t size;
  };

  auto candidates_sorter = [](const field_candidate_t &a, const field_candidate_t &b) { return a.offset < b.offset; };

  auto sorted_candidates_from_groups = [target_symbol, expr_offset, expr_size,
                                        candidates_sorter](const expr_groups_t &expr_groups) -> std::vector<field_candidate_t> {
    std::vector<field_candidate_t> sorted_candidates;

    // A big-endian read of a multi-byte field reaches us as single-byte groups at rising offsets:
    // get_expr_groups only joins falling ones, which is what makes a group a little-endian read.
    // Bytes an expression uses side by side are one use of the field, so a run of them is one
    // candidate (a TCP sequence number, not four one-byte fields).
    bool in_byte_run = false;
    for (const expr_group_t &group : expr_groups) {
      if (!group.has_symbol || group.symbol != target_symbol || group.offset < expr_offset || group.offset >= expr_offset + expr_size) {
        in_byte_run = false;
        continue;
      }

      const bytes_t offset = group.offset - expr_offset;
      const bytes_t size   = std::min(group.size, expr_offset + expr_size - group.offset);

      if (in_byte_run && size == 1 && sorted_candidates.back().offset + sorted_candidates.back().size == offset) {
        sorted_candidates.back().size++;
        continue;
      }

      sorted_candidates.emplace_back(offset, size);
      in_byte_run = size == 1;
    }

    std::sort(sorted_candidates.begin(), sorted_candidates.end(), candidates_sorter);

    std::vector<field_candidate_t> sorted_complete_candidates;

    bytes_t offset = 0;
    for (const field_candidate_t &candidate : sorted_candidates) {
      if (candidate.offset < offset) {
        continue; // Read more than once in the expression.
      }

      if (candidate.offset == offset) {
        sorted_complete_candidates.push_back(candidate);
        offset += candidate.size;
      } else {
        const bytes_t size = candidate.offset - offset;
        sorted_complete_candidates.emplace_back(offset, size);
        offset += size;
      }
    }

    if (offset < expr_size) {
      const bytes_t size = expr_size - offset;
      sorted_complete_candidates.emplace_back(offset, size);
    }

    return sorted_complete_candidates;
  };

  auto merge_sorted_candidates = [candidates_sorter](const std::vector<field_candidate_t> &a,
                                                     const std::vector<field_candidate_t> &b) -> std::vector<field_candidate_t> {
    std::vector<field_candidate_t> result;

    result.insert(result.end(), a.begin(), a.end());
    result.insert(result.end(), b.begin(), b.end());

    std::sort(result.begin(), result.end(), candidates_sorter);

    size_t i = 0;
    while (i + 1 < result.size()) {
      if (result[i].offset == result[i + 1].offset) {
        const bytes_t max_size = std::max(result[i].size, result[i + 1].size);
        const bytes_t min_size = std::min(result[i].size, result[i + 1].size);

        if (max_size == min_size) {
          result.erase(result.begin() + i + 1);
          continue;
        }

        result[i].size       = min_size;
        result[i + 1].offset = result[i].offset + min_size;
        result[i + 1].size   = max_size - min_size;
        continue;
      }

      if (result[i].offset + result[i].size >= result[i + 1].offset) {
        result[i].size = result[i + 1].offset - result[i].offset;
      }

      i++;
    }

    return result;
  };

  std::vector<field_candidate_t> best_candidates = sorted_candidates_from_groups(groups);

  next->visit_nodes([expr_offset, expr_size, sorted_candidates_from_groups, merge_sorted_candidates, &best_candidates](const BDDNode *node) {
    const std::vector<expr_groups_t> expr_groups = node->get_expr_groups();

    for (const expr_groups_t &subgroup : expr_groups) {
      const std::vector<field_candidate_t> sorted_candidates = sorted_candidates_from_groups(subgroup);
      best_candidates                                        = merge_sorted_candidates(best_candidates, sorted_candidates);
    }

    return BDDNodeVisitAction::Continue;
  });

  if (best_candidates.size() == 1 && !fallback_fields.empty()) {
    std::vector<field_candidate_t> fallback_candidates;
    for (const byte_range_t &field : fallback_fields) {
      fallback_candidates.emplace_back(field.offset, field.size);
    }
    std::sort(fallback_candidates.begin(), fallback_candidates.end(), candidates_sorter);
    best_candidates = merge_sorted_candidates(best_candidates, fallback_candidates);
  }

  for (const field_candidate_t &candidate : best_candidates) {
    klee::ref<klee::Expr> extracted      = solver_toolbox.exprBuilder->Extract(expr, candidate.offset * 8, candidate.size * 8);
    klee::ref<klee::Expr> candidate_expr = simplify(extracted);
    expr_struct.fields.push_back(candidate_expr);
  }

  klee::ref<klee::Expr> reconstructed_expr = concat_exprs(expr_struct.fields);
  if (!solver_toolbox.are_exprs_always_equal(expr, reconstructed_expr)) {
    panic("*** Bug in struct field extraction ***\nHdr: %s\nReconstructed: %s", expr_to_string(expr, true).c_str(),
          expr_to_string(reconstructed_expr, true).c_str());
  }

  return true;
}

std::optional<Call::vector_conditional_write_result_t> Call::get_vector_conditional_write_data() const {
  vector_conditional_write_result_t result;

  if (call.function_name != "vector_borrow") {
    return {};
  }

  const std::vector<const Call *> vector_returns = get_vector_returns_from_borrow();
  if (vector_returns.size() < 2) {
    return {};
  }

  klee::ref<klee::Expr> vb_value = call.extra_vars.at("borrowed_cell").second;

  std::vector<const Call *> reads;
  std::vector<const Call *> writes;

  for (const Call *vr : vector_returns) {
    klee::ref<klee::Expr> vr_value = vr->get_call().args.at("value").in;
    if (solver_toolbox.are_exprs_always_equal(vb_value, vr_value)) {
      reads.push_back(vr);
    } else {
      writes.push_back(vr);
    }
  }

  if (writes.size() != 1) {
    return {};
  }

  result.vector_return_reads = reads;
  result.vector_return_write = writes[0];

  result.conditions = result.vector_return_write->get_additional_constraints_against_base_node(id);

  return result;
}

const Call *Call::get_past_map_get_from_map_put() const {
  if (call.function_name != "map_put") {
    return nullptr;
  }

  const addr_t put_map          = expr_addr_to_obj_addr(call.args.at("map").expr);
  klee::ref<klee::Expr> put_key = call.args.at("key").in;

  const Call *target_map_get = nullptr;

  for (const Call *map_get : get_prev_functions({"map_get"})) {
    const call_t &mg             = map_get->get_call();
    const addr_t mg_map          = expr_addr_to_obj_addr(mg.args.at("map").expr);
    klee::ref<klee::Expr> mg_key = mg.args.at("key").in;

    if (mg_map == put_map && solver_toolbox.are_exprs_always_equal(mg_key, put_key)) {
      target_map_get = map_get;
      break;
    }
  }

  return target_map_get;
}

std::vector<symbol_translation_t> Call::sync_local_symbols_and_recursively_update_children() {
  std::vector<symbol_translation_t> translations;

  const Symbols current_generated_symbols = generated_symbols;
  for (const symbol_t &symbol : current_generated_symbols.get()) {
    const std::string new_name = symbol.base + "__" + std::to_string(id);
    if (new_name == symbol.name) {
      continue;
    }

    const symbol_t new_symbol = symbol_manager->create_symbol(new_name, symbol.expr->getWidth());
    recursive_translate_symbol(symbol, new_symbol);

    translations.emplace_back(symbol, new_symbol);
  }

  return translations;
}

} // namespace LibBDD
