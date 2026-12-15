#pragma once

#include <LibCore/Types.h>

#include <unordered_set>
#include <optional>

#include <klee/Expr/Expr.h>
#include <klee/Expr/Constraints.h>

namespace LibCore {

std::string expr_to_string(klee::ref<klee::Expr> expr, bool one_liner = false);
std::string pretty_print_expr(klee::ref<klee::Expr> expr, bool use_signed = true);
// Prints at most `max_depth` nested operator levels, eliding deeper subexpressions as "..."
// (0 = unlimited). Bounds both the output and the cost on expressions with heavy sharing.
std::string pretty_print_expr(klee::ref<klee::Expr> expr, bool use_signed, unsigned max_depth);

bool is_readLSB(klee::ref<klee::Expr> expr);
bool is_readLSB(klee::ref<klee::Expr> expr, std::string &symbol);
bool is_readLSB_of_symbol(klee::ref<klee::Expr> expr, const std::string &symbol);
bool is_packet_readLSB(klee::ref<klee::Expr> expr);
bool is_packet_readLSB(klee::ref<klee::Expr> expr, bytes_t &offset, int &n_bytes);
bool is_bool(klee::ref<klee::Expr> expr);
bool is_constant(klee::ref<klee::Expr> expr);
bool is_constant_signed(klee::ref<klee::Expr> expr);
// A constant or a whole read of one value: usable as an operand directly, a leaf of an expression.
bool is_plain_value(klee::ref<klee::Expr> expr);
// `expr` with every subexpression equal to `from` replaced by `to` (a null `expr` stays null).
klee::ref<klee::Expr> substitute_expr(klee::ref<klee::Expr> expr, klee::ref<klee::Expr> from, klee::ref<klee::Expr> to);

// The *shape* of an expression is its tree of operators and widths, with the plain values at
// the leaves (constants, whole reads of a symbol or of packet bytes) left out: `(a ^ 5) + b` and
// `(x ^ 7) + y` have the same shape, `(a ^ 5) - b` does not, nor does `(a ^ 5) + (b ^ 6)`. Two
// computations of the same shape are the same instructions on different inputs.
//
// `expr` with every plain leaf replaced by a zero of its width. Two expressions of the same
// shape blank to equal expressions, so the result keys a table of expressions by shape.
klee::ref<klee::Expr> blank_plain_leaves(klee::ref<klee::Expr> expr);
// Whether `a` and `b` have the same shape. Every pair of plain leaves that differ between them
// is appended to `pairs` as (`a`'s, `b`'s), in the order the leaves are met; an equal pair of
// leaves is not. Equal expressions have the same shape and add nothing.
bool same_shape(klee::ref<klee::Expr> a, klee::ref<klee::Expr> b, std::vector<std::pair<klee::ref<klee::Expr>, klee::ref<klee::Expr>>> &pairs);
bool is_conditional(klee::ref<klee::Expr> expr);
bool match_endian_swap_pattern(klee::ref<klee::Expr> expr, klee::ref<klee::Expr> &target);

// A read of consecutive bytes of one array: a byte, or a concatenation of bytes in
// little-endian order (the most significant byte has the highest address, the form of a
// ReadLSB) or in network order (an NF byte-swapping its little-endian read).
struct consecutive_bytes_t {
  std::string array;
  u32 lo; // Lowest address.
  u32 hi; // Highest address.
  bool network_order;
  std::vector<klee::ref<klee::Expr>> bytes; // The byte reads, by increasing address.
};
std::optional<consecutive_bytes_t> get_consecutive_bytes(klee::ref<klee::Expr> expr);
klee::ref<klee::Expr> swap_endianness(klee::ref<klee::Expr> expr);
// A byte swap written the way DPDK's rte_bswap* do it (byte masks and shifts), of any width;
// `target` is the value being swapped.
bool match_byte_swap_pattern(klee::ref<klee::Expr> expr, klee::ref<klee::Expr> &target);
// Rewrite every byte swap in `expr` as the byte reordering it is (Concat of Extracts).
klee::ref<klee::Expr> canonicalize_byte_swaps(klee::ref<klee::Expr> expr);

i64 get_constant_signed(klee::ref<klee::Expr> expr);
bool manager_contains(const klee::ConstraintSet &constraints, klee::ref<klee::Expr> expr);
klee::ConstraintSet join_managers(const klee::ConstraintSet &m1, const klee::ConstraintSet &m2);
addr_t expr_addr_to_obj_addr(klee::ref<klee::Expr> obj_addr);
klee::ref<klee::Expr> constraint_from_expr(klee::ref<klee::Expr> expr);
klee::ref<klee::Expr> filter(klee::ref<klee::Expr> expr, const std::vector<std::string> &allowed_symbols);
klee::ref<klee::Expr> simplify(klee::ref<klee::Expr> expr);
klee::ref<klee::Expr> simplify_conditional(klee::ref<klee::Expr> condition);
klee::ref<klee::Expr> concat_exprs(const std::vector<klee::ref<klee::Expr>> &exprs, bool left_to_right = true);
klee::ref<klee::Expr> stitch_conditions(const std::vector<klee::ref<klee::Expr>> &conditions);
bool is_increment_by_one(klee::ref<klee::Expr> old_expr, klee::ref<klee::Expr> new_expr);
std::optional<klee::ref<klee::Expr>> get_increment_delta(klee::ref<klee::Expr> old_expr, klee::ref<klee::Expr> new_expr);
bool is_condition_from_symbol(klee::ref<klee::Expr> condition, const std::string &symbol);
std::string expr_to_ascii(klee::ref<klee::Expr> expr);
// An upper bound on the bits the value can occupy, from its shape.
bits_t max_value_bits(klee::ref<klee::Expr> value);
// The low bits, or zero-extended. Built by KLEE, which folds.
klee::ref<klee::Expr> resize_expr(klee::ref<klee::Expr> value, bits_t width);
// Without the zero/sign extensions and low-bit extracts around it.
klee::ref<klee::Expr> strip_width_casts(klee::ref<klee::Expr> value);
bool expr_reads_symbol(klee::ref<klee::Expr> expr, const std::string &symbol);
std::vector<klee::ref<klee::Expr>> get_and_or_operands(klee::ref<klee::Expr> condition);
klee::ref<klee::Expr> strip_negations(klee::ref<klee::Expr> condition);
klee::ref<klee::Expr> replace_symbol_reads(klee::ref<klee::Expr> expr, const std::string &symbol, klee::ref<klee::Expr> value);
// Whether a whole sub-expression of `expr` always equals `value`.
bool has_subexpr_equal_to(klee::ref<klee::Expr> expr, klee::ref<klee::Expr> value);

struct expr_pos_t {
  bits_t offset;
  bits_t size;
};

bool is_smaller_expr_contained_in_expr(klee::ref<klee::Expr> smaller_expr, klee::ref<klee::Expr> expr, expr_pos_t &pos);
std::vector<klee::ref<klee::Expr>> split_expr(klee::ref<klee::Expr> expr, expr_pos_t pos);

struct expr_mod_t {
  bits_t offset;
  bits_t width;
  klee::ref<klee::Expr> expr;

  expr_mod_t(bits_t _offset, bits_t _width, klee::ref<klee::Expr> _expr) : offset(_offset), width(_width), expr(_expr) {}
  expr_mod_t(const expr_mod_t &mod)            = default;
  expr_mod_t(expr_mod_t &&mod)                 = default;
  expr_mod_t &operator=(const expr_mod_t &mod) = default;
};

std::vector<expr_mod_t> build_expr_mods(klee::ref<klee::Expr> before, klee::ref<klee::Expr> after);

struct expr_struct_t {
  klee::ref<klee::Expr> expr;
  std::vector<klee::ref<klee::Expr>> fields;
};

std::vector<klee::ref<klee::Expr>> break_expr_into_structs_aware_chunks(klee::ref<klee::Expr> expr, const std::vector<expr_struct_t> &expr_struct,
                                                                        std::optional<bytes_t> max_chunk_size = std::nullopt);

std::vector<klee::ref<klee::Expr>> bytes_in_expr(klee::ref<klee::Expr> expr, bool force_big_endian_for_constants = false);

struct expr_byte_swap_t {
  bytes_t byte0;
  bytes_t byte1;
};

std::vector<expr_byte_swap_t> get_expr_byte_swaps(klee::ref<klee::Expr> before, klee::ref<klee::Expr> after);

struct expr_group_t {
  bool has_symbol;
  std::string symbol;
  bytes_t offset;
  bytes_t size;
  klee::ref<klee::Expr> expr;
};

using expr_groups_t = std::vector<expr_group_t>;

std::vector<expr_group_t> get_expr_groups(klee::ref<klee::Expr> expr);
std::vector<expr_group_t> get_expr_groups_from_condition(klee::ref<klee::Expr> expr);

struct symbolic_read_t {
  bytes_t byte;
  std::string symbol;
};

struct symbolic_read_hash_t {
  std::size_t operator()(const symbolic_read_t &s) const noexcept;
};

struct symbolic_read_equal_t {
  bool operator()(const symbolic_read_t &a, const symbolic_read_t &b) const noexcept;
};

using symbolic_reads_t = std::unordered_set<symbolic_read_t, symbolic_read_hash_t, symbolic_read_equal_t>;

symbolic_reads_t get_unique_symbolic_reads(klee::ref<klee::Expr> expr, std::optional<std::string> symbol_filter = std::nullopt);

} // namespace LibCore