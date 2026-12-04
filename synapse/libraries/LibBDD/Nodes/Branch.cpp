#include <algorithm>

#include <LibBDD/Nodes/Branch.h>
#include <LibBDD/Nodes/Call.h>
#include <LibCore/Solver.h>
#include <LibBDD/Nodes/NodeManager.h>
#include <LibCore/Expr.h>

namespace LibBDD {

using LibCore::expr_addr_to_obj_addr;
using LibCore::expr_to_string;
using LibCore::symbol_t;

BDDNode *Branch::clone(BDDNodeManager &manager, bool recursive) const {
  BDDNode *clone;

  const BDDNode *on_true = get_on_true();

  if (recursive) {
    BDDNode *on_true_clone  = on_true ? on_true->clone(manager, true) : nullptr;
    BDDNode *on_false_clone = on_false ? on_false->clone(manager, true) : nullptr;
    clone                   = new Branch(id, nullptr, symbol_manager, on_true_clone, on_false_clone, condition);
    if (on_true_clone)
      on_true_clone->set_prev(clone);
    if (on_false_clone)
      on_false_clone->set_prev(clone);
  } else {
    clone = new Branch(id, symbol_manager, condition);
  }

  manager.add_node(clone);
  return clone;
}

std::vector<const BDDNode *> Branch::get_leaves() const {
  std::vector<const BDDNode *> terminating_ids;

  assert(next && "No on_true node");
  assert(on_false && "No on_false node");

  const std::vector<const BDDNode *> on_true_ids  = next->get_leaves();
  const std::vector<const BDDNode *> on_false_ids = on_false->get_leaves();

  terminating_ids.insert(terminating_ids.end(), on_true_ids.begin(), on_true_ids.end());
  terminating_ids.insert(terminating_ids.end(), on_false_ids.begin(), on_false_ids.end());

  return terminating_ids;
}

std::vector<BDDNode *> Branch::get_mutable_leaves() {
  std::vector<BDDNode *> terminating_ids;

  assert(next && "No on_true node");
  assert(on_false && "No on_false node");

  const std::vector<BDDNode *> on_true_ids  = next->get_mutable_leaves();
  const std::vector<BDDNode *> on_false_ids = on_false->get_mutable_leaves();

  terminating_ids.insert(terminating_ids.end(), on_true_ids.begin(), on_true_ids.end());
  terminating_ids.insert(terminating_ids.end(), on_false_ids.begin(), on_false_ids.end());

  return terminating_ids;
}

std::string Branch::dump(bool one_liner, bool id_name_only) const {
  std::stringstream ss;
  ss << id << ":";
  ss << "if";

  if (id_name_only) {
    return ss.str();
  }

  ss << " (";
  ss << expr_to_string(condition, one_liner);
  return ss.str();
}

bool Branch::is_parser_condition() const {
  std::vector<const Call *> future_borrows_on_true  = next->get_future_functions({"packet_borrow_next_chunk"}, true);
  std::vector<const Call *> future_borrows_on_false = on_false->get_future_functions({"packet_borrow_next_chunk"}, true);

  // The two sides must go on to parse the packet differently. Up to their next branch, one of them
  // borrows more headers than the other; or, further down, they borrow headers of other lengths
  // (a TCP header on one side and a UDP one on the other, say).
  if (future_borrows_on_true.size() == future_borrows_on_false.size()) {
    const auto borrowed_lengths = [](const BDDNode *side) {
      std::vector<u64> lengths;
      for (const Call *borrow : side->get_future_functions({"packet_borrow_next_chunk"})) {
        klee::ref<klee::Expr> length = borrow->get_call().args.at("length").expr;
        if (!LibCore::is_constant(length)) {
          return std::vector<u64>{};
        }
        lengths.push_back(LibCore::solver_toolbox.value_from_expr(length));
      }
      std::sort(lengths.begin(), lengths.end());
      return lengths;
    };
    if (borrowed_lengths(next) == borrowed_lengths(on_false)) {
      return false;
    }
  }

  // Not the device: the parser only sees the port, and the port-to-device mapping is a
  // control-plane table applied in ingress, so a parser can't select on it.
  const std::vector<std::string> allowed_names{"pkt_len", "packet_chunks"};
  const std::unordered_set<std::string> names = symbol_t::get_symbols_names(condition);

  for (const std::string &name : names) {
    auto found_it = std::find(allowed_names.begin(), allowed_names.end(), name);
    if (found_it == allowed_names.end()) {
      return false;
    }
  }

  return true;
}

} // namespace LibBDD