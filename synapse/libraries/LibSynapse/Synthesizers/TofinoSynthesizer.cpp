#include <LibSynapse/Synthesizers/TofinoSynthesizer.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Walk.h>

#include <LibCore/Strings.h>

#include <LibBDD/Unroll.h>

#include <functional>
#include <limits>
#include <regex>

namespace LibSynapse {
namespace Tofino {

using LibCore::dbg_mode_active;
using LibCore::expr_to_string;
using LibCore::get_unique_symbolic_reads;
using LibCore::is_conditional;
using LibCore::is_constant;
using LibCore::is_constant_signed;
using LibCore::match_endian_swap_pattern;
using LibCore::natural_compare;
using LibCore::simplify;
using LibCore::solver_toolbox;

namespace {

// Split a canonical ReadLSB into its first `keep` bytes (in packet order) and the rest.
//
// Rebuilt from the expression's own Read leaves, because both halves have to stay in the ReadLSB
// shape the transpiler recognises. Building them out of Extracts instead -- bytes_in_expr followed
// by concat_exprs -- yields byte-level Concats that visitConcat cannot render, which is how the
// first attempt at this died: "TODO: visitConcat: (Concat w32 (Concat w24 (ReadMSB w16 ...".
bool split_read(klee::ref<klee::Expr> expr, bytes_t keep, klee::ref<klee::Expr> &head, klee::ref<klee::Expr> &tail) {
  std::vector<klee::ref<klee::Expr>> leaves; // most significant byte first
  const std::function<void(klee::ref<klee::Expr>)> collect = [&](klee::ref<klee::Expr> e) {
    if (e->getKind() == klee::Expr::Concat) {
      collect(e->getKid(0));
      collect(e->getKid(1));
      return;
    }
    leaves.push_back(e);
  };
  collect(expr);

  const size_t n = expr->getWidth() / 8;
  if (leaves.size() != n || keep == 0 || keep >= n) {
    return false;
  }
  for (const klee::ref<klee::Expr> &leaf : leaves) {
    if (leaf->getWidth() != 8) {
      return false;
    }
  }

  const auto rebuild = [](std::vector<klee::ref<klee::Expr>>::const_iterator begin, std::vector<klee::ref<klee::Expr>>::const_iterator end) {
    klee::ref<klee::Expr> out = *(end - 1);
    for (auto it = end - 1; it != begin;) {
      --it;
      out = solver_toolbox.exprBuilder->Concat(*it, out);
    }
    return out;
  };

  // Packet order is the reverse of `leaves`, so the first `keep` packet bytes are the last `keep`
  // entries and the remainder is everything before them.
  tail = rebuild(leaves.begin(), leaves.end() - keep);
  head = rebuild(leaves.end() - keep, leaves.end());
  return true;
}

// An operation on an N-bit value zero-extended to the BDD's 32-bit int width, against a constant
// that fits in N bits, is really an N-bit operation. Emitted at 32 bits it needs a cast that
// violates Tofino2's action constraints; written narrow it is
// `hdr.hdr2.data4[7:0] | 8w0x12`. Bitwise only -- narrowing an add or a shift would lose a carry.
klee::ref<klee::Expr> narrow_widened_bitop(klee::ref<klee::Expr> e) {
  switch (e->getKind()) {
  case klee::Expr::And:
  case klee::Expr::Or:
  case klee::Expr::Xor:
    break;
  default:
    return nullptr;
  }

  klee::ref<klee::Expr> zext = e->getKid(0);
  klee::ref<klee::Expr> cnst = e->getKid(1);
  if (zext->getKind() == klee::Expr::Constant) {
    std::swap(zext, cnst);
  }
  if (zext->getKind() != klee::Expr::ZExt || cnst->getKind() != klee::Expr::Constant) {
    return nullptr;
  }

  const klee::ref<klee::Expr> inner = zext->getKid(0);
  const bits_t narrow               = inner->getWidth();
  if (narrow >= e->getWidth() || narrow > 64) {
    return nullptr;
  }

  const u64 value = LibCore::solver_toolbox.value_from_expr(cnst);
  if (narrow < 64 && (value >> narrow) != 0) {
    return nullptr;
  }

  const klee::ref<klee::Expr> narrowed_const = LibCore::solver_toolbox.exprBuilder->Constant(value, narrow);
  switch (e->getKind()) {
  case klee::Expr::And:
    return LibCore::solver_toolbox.exprBuilder->And(inner, narrowed_const);
  case klee::Expr::Or:
    return LibCore::solver_toolbox.exprBuilder->Or(inner, narrowed_const);
  default:
    return LibCore::solver_toolbox.exprBuilder->Xor(inner, narrowed_const);
  }
}

constexpr const u16 CUCKOO_CODE_PATH = 0xffff;

constexpr const char *const MARKER_CPU_HEADER                  = "CPU_HEADER";
constexpr const char *const MARKER_RECIRC_HEADER               = "RECIRCULATION_HEADER";
constexpr const char *const MARKER_CUSTOM_HEADERS              = "CUSTOM_HEADERS";
constexpr const char *const MARKER_INGRESS_HEADERS             = "INGRESS_HEADERS";
constexpr const char *const MARKER_INGRESS_METADATA            = "INGRESS_METADATA";
constexpr const char *const MARKER_INGRESS_PARSER              = "INGRESS_PARSER";
constexpr const char *const MARKER_INGRESS_PARSER_DECLARATIONS = "INGRESS_PARSER_DECLARATIONS";
// The clock in the egress: the ingress's, carried in the egress-state header (see the crossing).
constexpr const char *const EGRESS_TIME                         = "hdr.egress_state.time";
constexpr const char *const EGRESS_TIME_LOW                     = "hdr.egress_state.time_low";
constexpr const char *const MARKER_INGRESS_CONTROL              = "INGRESS_CONTROL";
constexpr const char *const MARKER_INGRESS_PRAGMAS              = "INGRESS_PRAGMAS";
constexpr const char *const MARKER_INGRESS_CONTROL_APPLY        = "INGRESS_CONTROL_APPLY";
constexpr const char *const MARKER_INGRESS_CONTROL_APPLY_RECIRC = "INGRESS_CONTROL_APPLY_RECIRC";
constexpr const char *const MARKER_INGRESS_DEPARSER             = "INGRESS_DEPARSER";
constexpr const char *const MARKER_INGRESS_DEPARSER_APPLY       = "INGRESS_DEPARSER_APPLY";
constexpr const char *const MARKER_EGRESS_HEADERS               = "EGRESS_HEADERS";
constexpr const char *const MARKER_EGRESS_METADATA              = "EGRESS_METADATA";
constexpr const char *const MARKER_EGRESS_STATE_HEADER          = "EGRESS_STATE_HEADER";
constexpr const char *const MARKER_INGRESS_EGRESS_STATE_FIELD   = "INGRESS_EGRESS_STATE_FIELD";
constexpr const char *const MARKER_EGRESS_EGRESS_STATE_FIELD    = "EGRESS_EGRESS_STATE_FIELD";
constexpr const char *const MARKER_INGRESS_EGRESS_DECISION      = "INGRESS_EGRESS_DECISION";
constexpr const char *const MARKER_EGRESS_PARSER_START          = "EGRESS_PARSER_START";
constexpr const char *const MARKER_EGRESS_PARSER                = "EGRESS_PARSER";
constexpr const char *const MARKER_EGRESS_CONTROL               = "EGRESS_CONTROL";
constexpr const char *const MARKER_EGRESS_CONTROL_HELPERS       = "EGRESS_CONTROL_HELPERS";
constexpr const char *const MARKER_EGRESS_CONTROL_APPLY         = "EGRESS_CONTROL_APPLY";
constexpr const char *const MARKER_EGRESS_DEPARSER              = "EGRESS_DEPARSER";
constexpr const char *const MARKER_EGRESS_DEPARSER_APPLY        = "EGRESS_DEPARSER_APPLY";
constexpr const char *const MARKER_CONTROL_BLOCKS               = "CONTROL_BLOCKS";
constexpr const char *const MARKER_PARSE_RECIRC                 = "PARSE_RECIRC";
constexpr const char *const MARKER_PARSE_CPU                    = "PARSE_CPU";
constexpr const char *const MARKER_INGRESS_APPLY_START          = "INGRESS_APPLY_START";
constexpr const char *const MARKER_INGRESS_LEAVE                = "INGRESS_LEAVE";
constexpr const char *const MARKER_INGRESS_FWD                  = "INGRESS_FWD";
constexpr const char *const MARKER_INGRESS_FWD_TO_CPU           = "INGRESS_FWD_TO_CPU";
constexpr const char *const MARKER_INGRESS_FWD_NF_DEV           = "INGRESS_FWD_NF_DEV";
constexpr const char *const MARKER_INGRESS_APPLY_AFTER_PASSES   = "INGRESS_APPLY_AFTER_PASSES";

constexpr const char *const MARKER_CUCKOO_IDX_WIDTH       = "CUCKOO_IDX_WIDTH";
constexpr const char *const MARKER_CUCKOO_ENTRIES         = "CUCKOO_ENTRIES";
constexpr const char *const MARKER_CUCKOO_BLOOM_IDX_WIDTH = "CUCKOO_BLOOM_IDX_WIDTH";
constexpr const char *const MARKER_CUCKOO_BLOOM_ENTRIES   = "CUCKOO_BLOOM_ENTRIES";
constexpr const char *const MARKER_CUCKOO_POLY_1          = "CUCKOO_POLY_1";
constexpr const char *const MARKER_CUCKOO_POLY_2          = "CUCKOO_POLY_2";

constexpr const char *const TEMPLATE_FILENAME                   = "tofino.template.p4";
constexpr const char *const TEMPLATE_CUCKOO_HASH_TABLE_FILENAME = "cuckoo_hash_table.template.p4";

// A meter returns GREEN(0), YELLOW(1|2) or RED(3); a single rate two-colour policer only ever sees
// green and red. The 4 bytes are the frame check sequence (see visit(MeterUpdate)).
constexpr const bits_t METER_COLOR_WIDTH = 8;
constexpr const int METER_COLOR_GREEN    = 0;
constexpr const int METER_COLOR_RED      = 3;
constexpr const int METER_FCS_BYTES      = 4;

template <class T> const T *get_tofino_ds(const EP *ep, DS_ID id) {
  const Context &ctx              = ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  const Tofino::DS *ds            = tofino_ctx->get_data_structures().get_ds_from_id(id);
  assert(ds && "DS not found");
  return dynamic_cast<const T *>(ds);
}

const Parser &get_tofino_parser(const EP *ep) {
  const Context &ctx              = ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  const TNA &tna                  = tofino_ctx->get_tna();
  return *tna.parser;
}

// Whether an ALU op's statement carries a constant bf-p4c turns into action data: anything past
// the smallest immediates, shift amounts and read offsets aside. A keyless table whose action
// computes in the hash unit takes the hit pathway and cannot carry action data ("the driver can
// only currently program the miss pathway"), so such statements go to a companion action.
bool carries_action_data(const compute_op_t &op) {
  if (op.in_hash || op.kind != ComputeOpKind::ALU || op.args.empty()) {
    return false;
  }
  bool found                                            = false;
  std::function<void(klee::ref<klee::Expr>, bool)> scan = [&](klee::ref<klee::Expr> expr, bool amount) {
    if (expr.isNull() || found || expr->getKind() == klee::Expr::Read) {
      return;
    }
    if (is_constant(expr)) {
      found = !amount && expr->getWidth() <= 64 && solver_toolbox.value_from_expr(expr) > 7;
      return;
    }
    const bool shift = expr->getKind() == klee::Expr::Shl || expr->getKind() == klee::Expr::LShr || expr->getKind() == klee::Expr::AShr;
    for (unsigned i = 0; i < expr->getNumKids(); i++) {
      scan(expr->getKid(i), shift && i == 1);
    }
  };
  scan(op.args.front(), false);
  return found;
}

// A vector cell read as is: byte reads of one vector_data symbol and nothing else, no arithmetic on
// the way (which would make a number of it).
bool is_plain_vector_read(klee::ref<klee::Expr> expr) {
  switch (expr->getKind()) {
  case klee::Expr::Concat:
    return is_plain_vector_read(expr->getKid(0)) && is_plain_vector_read(expr->getKid(1));
  case klee::Expr::Read: {
    const klee::ReadExpr *read = llvm::dyn_cast<const klee::ReadExpr>(expr.get());
    return symbol_t::base_from_name(read->updates.root->name) == "vector_data";
  }
  default:
    return false;
  }
}

} // namespace

TofinoSynthesizer::Transpiler::Transpiler(TofinoSynthesizer *_synthesizer) : synthesizer(_synthesizer) {}

code_t TofinoSynthesizer::Transpiler::transpile_constant(klee::ref<klee::Expr> expr, bool swap_endianness) {
  assert(is_constant(expr) && "Expected a constant expression");

  const bytes_t width = expr->getWidth() / 8;

  coder_t code;
  code << width * 8 << "w0x";

  for (size_t byte = 0; byte < width; byte++) {
    const bytes_t offset          = swap_endianness ? byte : width - byte - 1;
    klee::ref<klee::Expr> extract = solver_toolbox.exprBuilder->Extract(expr, offset * 8, 8);
    const u64 byte_value          = solver_toolbox.value_from_expr(extract);

    std::stringstream ss;
    ss << std::hex << std::setw(2) << std::setfill('0') << byte_value;
    code << ss.str();
  }

  return code.dump();
}

code_t TofinoSynthesizer::Transpiler::swap_endianness(const code_t &expr, bits_t size) {
  coder_t code;

  if (size == 16) {
    code << "bswap16(" << expr << ")";
  } else if (size == 32) {
    code << "bswap32(" << expr << ")";
  } else if (size == 64) {
    code << "bswap64(" << expr << ")";
  } else {
    panic("FIXME: incompatible endian swap size %d", size);
  }

  return code.dump();
}

code_t TofinoSynthesizer::Transpiler::transpile(klee::ref<klee::Expr> expr, transpiler_opt_t opt,
                                                std::map<klee::ref<klee::Expr>, code_t> _temporary_transpilations) {
  loaded_opt               = opt;
  temporary_transpilations = _temporary_transpilations;

  if (const std::optional<code_t> clock = synthesizer->transpile_fine_clock(expr)) {
    return *clock;
  }

  if (LibCore::dbg_mode_active) {
    std::cerr << "Transpiling: " << expr_to_string(expr) << "\n";
  }
  expr = simplify(expr);
  if (LibCore::dbg_mode_active) {
    std::cerr << "Simplified:  " << expr_to_string(expr) << "\n";
  }

  coders.emplace();
  coder_t &coder = coders.top();

  bool is_temp_expr = false;
  for (const auto &[temp_expr, temp_code] : temporary_transpilations) {
    if (solver_toolbox.are_exprs_always_equal(expr, temp_expr)) {
      coder << temp_code;
      is_temp_expr = true;
      break;
    }
  }

  klee::ref<klee::Expr> endian_swap_target;
  if (!is_temp_expr) {
    if (is_constant(expr)) {
      coder << transpile_constant(expr, opt & TRANSPILER_OPT_SWAP_CONST_ENDIANNESS);
    } else if (match_endian_swap_pattern(expr, endian_swap_target)) {
      const bits_t size = endian_swap_target->getWidth();
      coder << swap_endianness(transpile(endian_swap_target, loaded_opt, temporary_transpilations), size);
    } else if (std::optional<var_t> var = synthesizer->ingress_vars.get(expr, loaded_opt)) {
      coder << var->name;
    } else {
      // A visitor skips what it already visited, so each expression gets a fresh one.
      Transpiler visitor(synthesizer);
      visitor.loaded_opt               = loaded_opt;
      visitor.temporary_transpilations = temporary_transpilations;
      visitor.coders.emplace();
      visitor.visit(expr);
      coder << visitor.coders.top().dump();
    }
  }

  code_t code = coder.dump();
  coders.pop();

  assert(!code.empty() && "Empty code");
  return code;
}

code_t TofinoSynthesizer::Transpiler::type_from_size(bits_t size) {
  coder_t coder;
  coder << "bit<" << size << ">";
  return coder.dump();
}

code_t TofinoSynthesizer::Transpiler::type_from_expr(klee::ref<klee::Expr> expr) {
  klee::Expr::Width width = expr->getWidth();
  assert(width != klee::Expr::InvalidWidth && "Invalid width");

  if (is_conditional(expr)) {
    return "bool";
  }

  return type_from_size(width);
}

code_t TofinoSynthesizer::Transpiler::type_from_register_out_value(RegisterActionOutValueSize out_value_size, bits_t stored_value_size) {
  bits_t width = 0;

  switch (out_value_size) {
  case RegisterActionOutValueSize::SameAsStoredValue:
    width = stored_value_size;
    break;
  case RegisterActionOutValueSize::Bool:
    return "bool";
  case RegisterActionOutValueSize::UInt8:
    width = 8;
    break;
  case RegisterActionOutValueSize::UInt16:
    width = 16;
    break;
  case RegisterActionOutValueSize::UInt32:
    width = 32;
    break;
  }

  return type_from_size(width);
}

code_t TofinoSynthesizer::Transpiler::transpile_literal(u64 value, bits_t size, bool hex) {
  coder_t coder;

  coder << size << "w";

  if (!hex) {
    coder << value;
  } else {
    std::stringstream ss;
    ss << "0x";
    ss << std::hex;

    switch (size) {
    case 8: {
      ss << std::setw(2);
      ss << std::setfill('0');
      break;
    }
    case 16: {
      ss << std::setw(4);
      ss << std::setfill('0');
      break;
    }
    case 32: {
      ss << std::setw(8);
      ss << std::setfill('0');
      break;
    }
    case 64: {
      ss << std::setw(16);
      ss << std::setfill('0');
      break;
    }
    }

    ss << value;
    coder << ss.str();
  }

  return coder.dump();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitRead(const klee::ReadExpr &e) {
  klee::ref<klee::Expr> expr = const_cast<klee::ReadExpr *>(&e);

  coder_t &coder = coders.top();

  if (std::optional<TofinoSynthesizer::var_t> var = synthesizer->ingress_vars.get(expr, loaded_opt)) {
    coder << var->name;
    return Action::skipChildren();
  }

  std::cerr << expr_to_string(expr) << "\n";
  synthesizer->dbg_vars();

  panic("TODO: visitRead: %s", expr_to_string(expr).c_str());
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitNotOptimized(const klee::NotOptimizedExpr &e) {
  panic("TODO: visitNotOptimized");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSelect(const klee::SelectExpr &e) {
  panic("TODO: visitSelect");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitConcat(const klee::ConcatExpr &e) {
  klee::ref<klee::Expr> expr = const_cast<klee::ConcatExpr *>(&e);
  coder_t &coder             = coders.top();

  if (std::optional<TofinoSynthesizer::var_t> var = synthesizer->ingress_vars.get(expr, loaded_opt)) {
    coder << var->name;
    return Action::skipChildren();
  }

  // Header fields are cut at natural widths, not at whatever boundary the program happens to read
  // (see guess_struct_fields_from_expr). So a read of part of a field arrives here as a concat of
  // its bytes with no variable of its own: render it as a slice of the field that contains it.
  for (const TofinoSynthesizer::var_t &hdr_var : synthesizer->hdr_vars.get_all()) {
    if (hdr_var.expr.isNull() || hdr_var.expr->getWidth() < expr->getWidth()) {
      continue;
    }
    for (unsigned lo = 0; lo + expr->getWidth() <= hdr_var.expr->getWidth(); lo += 8) {
      klee::ref<klee::Expr> slice = solver_toolbox.exprBuilder->Extract(hdr_var.expr, lo, expr->getWidth());
      if (!solver_toolbox.are_exprs_always_equal(expr, slice)) {
        continue;
      }
      coder << hdr_var.name;
      coder << "[" << (lo + expr->getWidth() - 1) << ":" << lo << "]";
      return Action::skipChildren();
    }
  }

  std::cerr << expr_to_string(expr) << "\n";
  synthesizer->dbg_vars();

  panic("TODO: visitConcat: %s", expr_to_string(expr).c_str());
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitExtract(const klee::ExtractExpr &e) {
  klee::ref<klee::Expr> expr = const_cast<klee::ExtractExpr *>(&e);
  coder_t &coder             = coders.top();

  if (std::optional<TofinoSynthesizer::var_t> var = synthesizer->ingress_vars.get(expr, loaded_opt)) {
    coder << var->name;
    return Action::skipChildren();
  }

  // Render a bit-slice of an already-transpilable value: base[hi:lo].
  klee::ref<klee::Expr> base = e.getKid(0);
  if (synthesizer->ingress_vars.get(base, loaded_opt)) {
    coder << transpile(base, loaded_opt, temporary_transpilations);
    coder << "[" << (e.offset + e.width - 1) << ":" << e.offset << "]";
    return Action::skipChildren();
  }

  synthesizer->dbg_vars();
  panic("TODO: visitExtract: %s", expr_to_string(expr).c_str());
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitZExt(const klee::ZExtExpr &e) {
  klee::ref<klee::Expr> arg = e.getKid(0);
  coder_t &coder            = coders.top();

  if (std::optional<TofinoSynthesizer::var_t> var = synthesizer->ingress_vars.get(arg, loaded_opt)) {
    // HACK: hot fix for a Tofino bug related to bit slices and implicit conversions.
    // This is a temporary fix until we find a better solution.
    if (var->original_name == "meta.dev" && var->original_size == e.width) {
      coder << var->original_name;
      return Action::skipChildren();
    }
  }

  coder << "(";
  coder << type_from_size(e.width);
  coder << ")";
  coder << "(";
  coder << transpile(arg, loaded_opt, temporary_transpilations);
  coder << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSExt(const klee::SExtExpr &e) {
  panic("TODO: visitSExt");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitAdd(const klee::AddExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " + ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSub(const klee::SubExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " - ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitMul(const klee::MulExpr &e) {
  panic("TODO: visitMul");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitUDiv(const klee::UDivExpr &e) {
  panic("TODO: visitUDiv");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSDiv(const klee::SDivExpr &e) {
  panic("TODO: visitSDiv");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitURem(const klee::URemExpr &e) {
  panic("TODO: visitURem");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSRem(const klee::SRemExpr &e) {
  panic("TODO: visitSRem");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitNot(const klee::NotExpr &e) {
  coder_t &coder            = coders.top();
  klee::ref<klee::Expr> arg = e.getKid(0);

  // Negating a comparison: emit the flipped relational operator (e.g. !(a <= b) => a > b)
  // rather than a logical `!`. This keeps the result a single plain comparison, which is
  // required inside stateful-ALU register actions (where the swap condition lives) and is
  // cleaner in gateways too. Only the unsigned comparisons and Eq transpile their operands
  // verbatim; signed comparisons (which cast their operands) and anything else fall back to
  // a logical/bitwise complement below.
  const char *flipped_op = nullptr;
  switch (arg->getKind()) {
  case klee::Expr::Eq:
    flipped_op = " != ";
    break;
  case klee::Expr::Ne:
    flipped_op = " == ";
    break;
  case klee::Expr::Ult:
    flipped_op = " >= ";
    break;
  case klee::Expr::Ule:
    flipped_op = " > ";
    break;
  case klee::Expr::Ugt:
    flipped_op = " <= ";
    break;
  case klee::Expr::Uge:
    flipped_op = " < ";
    break;
  default:
    break;
  }

  if (flipped_op) {
    klee::ref<klee::Expr> lhs = arg->getKid(0);
    klee::ref<klee::Expr> rhs = arg->getKid(1);
    coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
    coder << flipped_op;
    coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";
    return Action::skipChildren();
  }

  // Boolean negation (width 1) vs bitwise complement (wider).
  coder << (e.getWidth() == 1 ? "!(" : "~(");
  coder << transpile(arg, loaded_opt, temporary_transpilations);
  coder << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitAnd(const klee::AndExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " & ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitOr(const klee::OrExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " | ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitXor(const klee::XorExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " ^ ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitShl(const klee::ShlExpr &e) {
  panic("TODO: visitShl");
  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitLShr(const klee::LShrExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " >> ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

// C shifts a narrow unsigned value as an int: an arithmetic shift of a value that was zero-extended,
// whose sign bit is clear, so it is the logical shift.
klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitAShr(const klee::AShrExpr &e) {
  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  if (lhs->getKind() != klee::Expr::ZExt) {
    panic("TODO: visitAShr of a value that can be negative");
  }

  coder_t &coder = coders.top();
  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " >> ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitEq(const klee::EqExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  klee::ref<klee::Expr> var_expr;
  klee::ref<klee::Expr> const_expr;

  if (is_constant(lhs)) {
    const_expr = lhs;
    var_expr   = rhs;
  } else {
    const_expr = rhs;
    var_expr   = lhs;
  }

  if (is_constant(const_expr)) {
    std::optional<TofinoSynthesizer::var_t> var = synthesizer->ingress_vars.get(var_expr, loaded_opt);
    if (var && var->is_bool()) {
      u64 value = solver_toolbox.value_from_expr(const_expr);
      if (value == 0) {
        coder << "!";
      }
      coder << var->name;
      return Action::skipChildren();
    }
  }

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " == ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitNe(const klee::NeExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  klee::ref<klee::Expr> var_expr;
  klee::ref<klee::Expr> const_expr;

  if (is_constant(lhs)) {
    const_expr = lhs;
    var_expr   = rhs;
  } else {
    const_expr = rhs;
    var_expr   = lhs;
  }

  if (is_constant(const_expr)) {
    std::optional<TofinoSynthesizer::var_t> var = synthesizer->ingress_vars.get(var_expr);
    if (var && var->is_bool()) {
      u64 value = solver_toolbox.value_from_expr(const_expr);
      if (value != 0) {
        coder << "!";
      }
      coder << var->name;
      return Action::skipChildren();
    }
  }

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " != ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitUlt(const klee::UltExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " < ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitUle(const klee::UleExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " <= ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitUgt(const klee::UgtExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " > ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitUge(const klee::UgeExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " >= ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSlt(const klee::SltExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " < ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSle(const klee::SleExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " <= ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSgt(const klee::SgtExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " > ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action TofinoSynthesizer::Transpiler::visitSge(const klee::SgeExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt, temporary_transpilations) << ")";
  coder << " >= ";
  coder << "(" << transpile(rhs, loaded_opt, temporary_transpilations) << ")";

  return Action::skipChildren();
}

code_t TofinoSynthesizer::get_parser_state_name(const ParserState *state, bool state_init) {
  coder_t coder;

  if (state_init) {
    coder << "parser_init";
    return coder.dump();
  }

  coder << "parser_";
  bool first = true;
  for (bdd_node_id_t id : state->ids) {
    if (!first) {
      coder << "_";
    } else {
      first = false;
    }
    coder << id;
  }

  return coder.dump();
}

// A register's index. Two of them on paths that exclude each other look overlayable to bf-p4c,
// which then also orders the tables writing one after those reading the other; a register read
// on one path and written on the other has no stage left to sit in (a register
// read on the data path, written from a lookup result on the DNS path).
void TofinoSynthesizer::declare_no_overlay(const var_t &var) { declare_pragma("pa_no_overlay", var); }

void TofinoSynthesizer::note_register_gress(const DS_ID &id) {
  const auto [it, first] = register_gress.insert({id, in_egress});
  assert_or_panic(first || it->second == in_egress, "Register %s is used from both the ingress and the egress", id.c_str());
}

void TofinoSynthesizer::declare_pragma(const code_t &pragma, const var_t &var) {
  coder_t &pragmas = code_template.get(MARKER_INGRESS_PRAGMAS);
  pragmas << "@" << pragma << "(\"" << (in_egress ? "egress" : "ingress") << "\", \"" << var.name << "\")\n";
}

void TofinoSynthesizer::declare_container_size(const code_t &field, bits_t bits) {
  if (sized_containers.insert(field).second) {
    coder_t &pragmas = code_template.get(MARKER_INGRESS_PRAGMAS);
    pragmas << "@pa_container_size(\"" << (in_egress ? "egress" : "ingress") << "\", \"" << field << "\", " << bits << ")\n";
  }
}

// A table's hit flag, as metadata. Not @pa_solitary: bf-p4c 9.13.4 then fails the PHV allocation
// of the cached-table programs ("Container H4 contains fields which overlap"), and the
// placement trouble the pragma once solved (a register gated by one table's hit and
// written from another's result) is settled by @pa_no_overlay on the register indices and the
// folded register increments.
void TofinoSynthesizer::assign_hit(const var_t &hit_var, coder_t &coder, const code_t &value) {
  declare_var_in_ingress_metadata(hit_var);
  coder.indent();
  coder << hit_var.name << " = " << value << ";\n";
}

void TofinoSynthesizer::declare_var_in_ingress_metadata(const var_t &var) {
  coder_t &ingress_metadata = get(MARKER_INGRESS_METADATA);
  if (!ingress_metadata_var_names.contains(var.name)) {
    var.declare(ingress_metadata);
  }
  ingress_metadata_var_names.insert(var.name);
}

void TofinoSynthesizer::survey_plan() {
  std::unordered_map<DS_ID, size_t> sites;
  target_ep->get_root()->visit_nodes([&](const EPNode *ep_node) {
    const Module *module = ep_node->get_module();
    if (!module) {
      return EPNodeVisitAction::Continue;
    }
    if (module->get_type() == ModuleType::Tofino_VectorRegisterLookup) {
      sites[dynamic_cast<const Tofino::VectorRegisterLookup *>(module)->get_id()]++;
    } else if (module->get_type() == ModuleType::Tofino_VectorRegisterUpdate) {
      sites[dynamic_cast<const Tofino::VectorRegisterUpdate *>(module)->get_id()]++;
    } else if (module->get_type() == ModuleType::Tofino_VectorRegisterModify) {
      vector_registers_sharing_actions.insert(dynamic_cast<const Tofino::VectorRegisterModify *>(module)->get_id());
    } else if (module->get_type() == ModuleType::Tofino_DecisionTreePredict) {
      const DS_ID id                   = dynamic_cast<const Tofino::DecisionTreePredict *>(module)->get_id();
      const DecisionTreeTables *tables = get_tofino_ds<DecisionTreeTables>(target_ep, id);
      decision_tree_fields.resize(std::max(decision_tree_fields.size(), tables->features.size()));
      for (size_t i = 0; i < tables->features.size(); i++) {
        decision_tree_fields[i].value_bits = std::max(decision_tree_fields[i].value_bits, tables->features[i].value_bits);
        decision_tree_fields[i].code_bits  = std::max(decision_tree_fields[i].code_bits, tables->features[i].code_bits);
      }
    }
    return EPNodeVisitAction::Continue;
  });

  for (const auto &[id, count] : sites) {
    if (count > MAX_REGISTER_ACTIONS) {
      vector_registers_sharing_actions.insert(id);
    }
  }
}

TofinoSynthesizer::var_t TofinoSynthesizer::register_operand_field(const Register *reg) {
  const var_t field = alloc_var(reg->id + "_operand", reg->value_size, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
  if (declared_ds.insert(field.name).second) {
    declare_var_in_ingress_metadata(field);
  }
  return field;
}

code_t TofinoSynthesizer::build_register_action_name(const Register *reg, RegisterActionType action, const EPNode *node) const {
  coder_t coder;
  coder << reg->id;
  coder << "_";
  switch (action) {
  case RegisterActionType::Read:
    coder << "read";
    break;
  case RegisterActionType::Write:
    coder << "write";
    break;
  case RegisterActionType::Swap:
    coder << "update";
    break;
  case RegisterActionType::Increment:
    coder << "inc";
    break;
  case RegisterActionType::Decrement:
    coder << "dec";
    break;
  case RegisterActionType::AddValue:
    coder << "add_value";
    break;
  case RegisterActionType::AddValueAndReturnOldValue:
    coder << "read_and_add";
    break;
  case RegisterActionType::MinValue:
    coder << "min";
    break;
  case RegisterActionType::MaxValue:
    coder << "max";
    break;
  case RegisterActionType::SetToOne:
    coder << "set_to_one";
    break;
  case RegisterActionType::SetToOneAndReturnOldValue:
    coder << "read_and_set";
    break;
  case RegisterActionType::ConditionalSetToOneAndReturnOldValue:
    coder << "read_and_cond_set";
    break;
  case RegisterActionType::IncrementAndReturnNewValue:
    coder << "inc_and_read";
    break;
  case RegisterActionType::ConditionalIncrementAndReturnOldValue:
    coder << "cond_inc_and_read";
    break;
  case RegisterActionType::ReadConditionalWrite:
    coder << "read_conditional_write";
    break;
  case RegisterActionType::ReadConditionalWriteReturnOther:
    coder << "read_conditional_write_return_other";
    break;
  case RegisterActionType::CalculateDiff:
    coder << "diff";
    break;
  case RegisterActionType::SampleEveryFourth:
    coder << "sample_every_fourth";
    break;
  case RegisterActionType::QueryTimestamp:
    coder << "query_timestamp";
    break;
  case RegisterActionType::QueryAndRefreshTimestamp:
    coder << "query_and_refresh_timestamp";
    break;
  case RegisterActionType::CheckValue:
    coder << "check_value";
    break;
  case RegisterActionType::ClaimIfStale:
    coder << "claim_if_stale";
    break;
  case RegisterActionType::IncOrSwap:
    coder << "inc_or_swap";
    break;
  }

  if (node) {
    coder << "_";
    coder << node->get_id();
  }

  return coder.dump();
}

void TofinoSynthesizer::emit_register_execute(const code_t &lhs, const code_t &action_name, const klee::ref<klee::Expr> &index,
                                              const code_t &index_code, const EPNode *ep_node, const std::vector<code_t> &extra_outs,
                                              bool shared_action) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  // Further return values (RegisterAction2/3) are out arguments of execute.
  code_t outs;
  for (const code_t &out : extra_outs) {
    outs += ", " + out;
  }

  const code_t call = action_name + ".execute(" + index_code + outs + ")";

  // Constant index: a plain keyless table, which tolerates fused action data -> emit inline
  // exactly as before (no change for the common case / other NFs).
  if (is_constant(index)) {
    const code_t statement = (lhs.empty() ? "" : lhs + " = ") + call + ";";
    ingress_apply.indent();
    ingress_apply << statement << "\n";
    if (const auto reg = register_of_action.find(action_name); reg != register_of_action.end() && !in_egress) {
      const code_t exec_action    = "regexec_" + action_name + "_" + std::to_string(ep_node->get_id());
      register_sites[exec_action] = {reg->second, register_capacity.at(reg->second), index};
      inline_executes.push_back({statement, exec_action});
    }
    return;
  }

  // Computed index -> hash_action table. Isolate the execute in its own named action so no
  // following statement can be fused into it (see header comment).
  const code_t exec_action = "regexec_" + action_name + (shared_action ? "_" + std::to_string(ep_node->get_id()) : "");

  // The action lives at control scope, so its index operand must be visible there. Metadata
  // (meta.*) and header (hdr.*) references are visible inside actions and keep their exact P4 type,
  // so use them directly. An apply-block local (e.g. a vector-borrow index `bit<32> index0 = ...`)
  // is not visible in the action, so materialize it into ingress metadata first and reference that.
  code_t action_index          = index_code;
  bool index_visible_in_action = index_code.rfind("meta.", 0) == 0 || index_code.rfind("hdr.", 0) == 0;

  // The low bits of a hash held in a variable of the control: read where they are. Masked into a
  // field of their own first, they cost the register a stage
  // (tofino/experiments/register-index-from-hash).
  if (!index_visible_in_action && index->getKind() == klee::Expr::And) {
    for (unsigned side = 0; side < 2; side++) {
      klee::ref<klee::Expr> mask  = index->getKid(side);
      klee::ref<klee::Expr> value = index->getKid(1 - side);
      if (!is_constant(mask)) {
        continue;
      }
      const u64 bits_kept                  = solver_toolbox.value_from_expr(mask);
      const bits_t kept                    = static_cast<bits_t>(std::popcount(bits_kept));
      const std::optional<var_t> value_var = ingress_vars.get(value);
      const bool low_bits                  = bits_kept != 0 && (bits_kept & (bits_kept + 1)) == 0 && kept < index->getWidth();
      if (low_bits && value_var && control_scope_source.contains(value_var->name)) {
        action_index = "(" + Transpiler::type_from_size(index->getWidth()) + ")" + control_scope_source.at(value_var->name) + "[" +
                       std::to_string(kept - 1) + ":0]";
        index_visible_in_action = true;
        break;
      }
    }
  }

  if (!index_visible_in_action) {
    // expr-based alloc_var (not the size-only one, whose null expr crashes the later is_bool pass);
    // it allocates a fresh uniquely-named metadata field and never collapses back onto the local.
    const var_t idx_var = alloc_var(exec_action + "_index", index, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(idx_var);
    declare_no_overlay(idx_var);
    ingress_apply.indent();
    ingress_apply << idx_var.name << " = " << index_code << ";\n";
    action_index = idx_var.name;
  }

  const code_t action_call = action_name + ".execute(" + action_index + outs + ")";

  if (const auto reg = register_of_action.find(action_name); reg != register_of_action.end() && !in_egress) {
    register_sites[exec_action] = {reg->second, register_capacity.at(reg->second), index};
  }

  coder_t &ingress = get(MARKER_INGRESS_CONTROL);
  ingress.indent();
  ingress << "action " << exec_action << "() {\n";
  ingress.inc();
  ingress.indent();
  if (lhs.empty()) {
    ingress << action_call << ";\n";
  } else {
    ingress << lhs << " = " << action_call << ";\n";
  }
  ingress.dec();
  ingress.indent();
  ingress << "}\n";

  ingress_apply.indent();
  ingress_apply << exec_action << "();\n";
}

void TofinoSynthesizer::transpile_action_decl(const code_t &action_name, const std::vector<code_t> &body) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  ingress.indent();
  ingress << "action " << action_name << "() {\n";
  ingress.inc();
  for (const code_t &statement : body) {
    ingress.indent();
    ingress << statement;
    ingress << "\n";
  }
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
}

void TofinoSynthesizer::transpile_action_decl(const code_t &action_name, const std::vector<klee::ref<klee::Expr>> &params, bool params_are_buffers) {
  assert(!params.empty() && "Empty action");

  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  std::vector<var_t> params_vars;

  for (klee::ref<klee::Expr> param : params) {
    const std::string param_name = action_name + "_param";
    const var_t param_value_var  = alloc_var(param_name, param, (params_are_buffers ? BUFFER : 0));

    params_vars.push_back(param_value_var);
    param_value_var.declare(ingress, TofinoSynthesizer::Transpiler::transpile_literal(0, param->getWidth()));
  }

  ingress.indent();
  ingress << "action " << action_name << "(";

  for (size_t i = 0; i < params.size(); i++) {
    const klee::ref<klee::Expr> param = params[i];

    if (i != 0) {
      ingress << ", ";
    }

    ingress << TofinoSynthesizer::Transpiler::type_from_expr(param);
    ingress << " ";
    ingress << "_" << params_vars[i].name;
  }

  ingress << ") {\n";

  ingress.inc();

  for (const var_t &param : params_vars) {
    ingress.indent();
    ingress << param.name;
    ingress << " = ";
    ingress << "_" << param.name;
    ingress << ";\n";
  }

  ingress.dec();
  ingress.indent();
  ingress << "}\n";

  ingress << "\n";
}

void TofinoSynthesizer::transpile_table_decl(const Table *table, const std::vector<klee::ref<klee::Expr>> &keys,
                                             const std::vector<klee::ref<klee::Expr>> &values, bool values_are_buffers,
                                             std::vector<var_t> &keys_vars) {
  if (declared_ds.find(table->id) != declared_ds.end()) {
    return;
  }

  for (size_t i = 0; i < keys.size(); i++) {
    const std::string key_name = "key_" + std::to_string(keys[i]->getWidth()) + "b_" + std::to_string(i);
    const var_t key_var        = alloc_var(key_name, keys[i], SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    keys_vars.push_back(key_var);
    declare_var_in_ingress_metadata(key_var);
  }

  transpile_table_decl(table, keys_vars, values, values_are_buffers);
}

void TofinoSynthesizer::transpile_table_decl(const Table *table, const std::vector<var_t> &keys_vars,
                                             const std::vector<klee::ref<klee::Expr>> &values, bool values_are_buffers) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  if (declared_ds.find(table->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(table->id);

  const code_t action_name = table->id + "_get_value";
  if (!values.empty()) {
    transpile_action_decl(action_name, values, values_are_buffers);
  }

  ingress.indent();
  ingress << "table " << table->id << " {\n";
  ingress.inc();

  ingress.indent();
  ingress << "key = {\n";
  ingress.inc();

  for (const var_t &key : keys_vars) {
    ingress.indent();
    ingress << key.name << ": exact;\n";
  }

  ingress.dec();
  ingress.indent();
  ingress << "}\n";

  ingress.indent();
  ingress << "actions = {";

  if (!values.empty()) {
    ingress << "\n";
    ingress.inc();

    ingress.indent();
    ingress << action_name << ";\n";

    ingress.dec();
    ingress.indent();
  } else {
    ingress << "\n";
    ingress.inc();

    ingress.indent();
    ingress << " NoAction;\n";

    ingress.dec();
    ingress.indent();
  }

  ingress << "}\n";

  ingress.indent();
  ingress << "size = " << table->capacity << ";\n";

  if (table->time_aware == TimeAware::Yes) {
    ingress.indent();
    ingress << "idle_timeout = true;\n";
  }

  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress << "\n";
}

void TofinoSynthesizer::transpile_lpm_decl(const LPM *lpm, const std::vector<klee::ref<klee::Expr>> &keys, klee::ref<klee::Expr> value) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  if (declared_ds.find(lpm->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(lpm->id);

  const code_t action_name = lpm->id + "_set_value";
  transpile_action_decl(action_name, {value}, false);

  // One ternary field per key field; the controller writes each prefix with its mask and a priority
  // by its length, which is what makes the ternary match a longest-prefix one. A field that is a
  // variable already (a header field, a metadata word) is matched as it is; the others are copied.
  std::vector<var_t> &key_vars = lpm_keys_vars[lpm->id];
  for (size_t i = 0; i < keys.size(); i++) {
    const std::optional<var_t> existing = ingress_vars.get(keys[i]);
    if (existing && existing->name.find('[') == code_t::npos && existing->name.find("++") == code_t::npos && existing->size == keys[i]->getWidth()) {
      key_vars.push_back(*existing);
      continue;
    }
    const var_t key_var = alloc_var(lpm->id + "_key_" + std::to_string(i), keys[i], EXACT_NAME | SKIP_STACK_ALLOC);
    key_var.declare(ingress, TofinoSynthesizer::Transpiler::transpile_literal(0, key_var.expr->getWidth()));
    key_vars.push_back(key_var);
  }

  ingress.indent();
  ingress << "table " << lpm->id << " {\n";
  ingress.inc();

  ingress.indent();
  ingress << "key = {\n";
  ingress.inc();

  for (const var_t &key_var : key_vars) {
    ingress.indent();
    ingress << key_var.name << ": ternary;\n";
  }

  ingress.dec();
  ingress.indent();
  ingress << "}\n";

  ingress.indent();
  ingress << "actions = { " << action_name << "; }\n";

  ingress.indent();
  ingress << "size = " << lpm->capacity << ";\n";

  ingress.dec();
  ingress.indent();
  ingress << "}\n";
}

static code_t register_pair_type(const Register *reg) { return reg->id + "_pair_t"; }

// Bits needed to address a register of the given capacity (ceil(log2(capacity))). A
// register .execute() needs an index field of exactly this width; a wider one (e.g. a
// 32-bit hash-derived index into a 64-entry register) is rejected as "too complex".
static bits_t register_index_bits(u32 capacity) {
  if (capacity <= 1) {
    return 1;
  }
  bits_t bits = 0;
  u32 n       = capacity - 1;
  while (n) {
    bits++;
    n >>= 1;
  }
  return bits;
}

void TofinoSynthesizer::transpile_register_decl(const Register *reg) {
  // A register is one instance in one gress: the state the egress updates is not the state a
  // later ingress pass reads. The search does not model this (a plan once used a
  // register from both), so it is caught here rather than compiled into a program bf-p4c rejects.
  note_register_gress(reg->id);

  // * Template:
  // Register<{VALUE_WIDTH}, _>({CAPACITY}, {INIT_VALUE}) {NAME};
  // * Example:
  // Register<bit<32>, _>(1024, 0) my_register;

  if (declared_ds.find(reg->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(reg->id);
  if (reg->get_num_parts() > 1) {
    registers_in_parts[reg->id] = {reg->capacity, reg->get_part_capacity()};
  }

  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  if (reg->paired) {
    const code_t field_type = TofinoSynthesizer::Transpiler::type_from_size(reg->value_size);
    coder_t &headers        = get(MARKER_CUSTOM_HEADERS);
    headers << "struct " << register_pair_type(reg) << " {\n";
    headers << "  " << field_type << " lo;\n";
    headers << "  " << field_type << " hi;\n";
    headers << "}\n\n";

    ingress.indent();
    ingress << "Register<" << register_pair_type(reg) << ",_>(" << reg->capacity << ") " << reg->id << ";\n";
    return;
  }

  const u64 init_value = 0;

  ingress.indent();
  ingress << "Register<";
  ingress << TofinoSynthesizer::Transpiler::type_from_size(reg->value_size);
  ingress << ",_>";

  ingress << "(";
  ingress << reg->capacity;
  ingress << ", ";
  ingress << init_value;
  ingress << ")";

  ingress << " ";

  ingress << reg->id;
  ingress << ";\n";
}

void TofinoSynthesizer::transpile_register_action_decl(const Register *reg, const code_t &action_name, RegisterActionType action_type,
                                                       std::optional<register_action_extras_t> extras, std::optional<bits_t> index_bits) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  register_of_action[action_name] = reg->id;
  register_capacity[reg->id]      = reg->capacity;

  const code_t value_type = TofinoSynthesizer::Transpiler::type_from_size(reg->value_size);
  const code_t index_type = TofinoSynthesizer::Transpiler::type_from_size(reg->index_size);
  const code_t out_value_type =
      register_action_types_with_out_value.contains(action_type)
          ? TofinoSynthesizer::Transpiler::type_from_register_out_value(register_action_types_with_out_value.at(action_type), reg->value_size)
          : "void";

  // A swap that returns the displaced value keeps it beside the stored one, so the action's value
  // operand is the {lo, hi} pair while the returned value stays a single field (out_value_type).
  // Its index is narrowed to the register's addressing width (see register_index_bits).
  const bool returns_displaced  = action_type == RegisterActionType::ReadConditionalWriteReturnOther || action_type == RegisterActionType::IncOrSwap;
  const code_t stored_type      = reg->paired ? register_pair_type(reg) : value_type;
  const code_t index_type_final = returns_displaced ? TofinoSynthesizer::Transpiler::type_from_size(register_index_bits(reg->capacity))
                                  : index_bits      ? TofinoSynthesizer::Transpiler::type_from_size(*index_bits)
                                                    : index_type;

  ingress.indent();
  ingress << "RegisterAction<";
  ingress << stored_type;
  ingress << ", ";
  ingress << index_type_final;
  ingress << ", ";
  ingress << out_value_type;
  ingress << ">";

  ingress << "(";
  ingress << reg->id;
  ingress << ")";

  ingress << " ";
  ingress << action_name;
  ingress << " = {\n";
  ingress.inc();

  switch (action_type) {
  case RegisterActionType::Read: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = value;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::Write: {
    assert_or_panic(extras.has_value() && extras->external_var.has_value(), "Expected a write value");

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value) {\n";

    ingress.inc();
    ingress.indent();
    ingress << "value = " << extras->external_var.value() << ";\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::Swap:
  case RegisterActionType::AddValueAndReturnOldValue:
  case RegisterActionType::MinValue:
  case RegisterActionType::MaxValue: {
    assert_or_panic(extras.has_value() && extras->external_var.has_value(), "Expected an operand");
    const code_t &operand = extras->external_var.value();

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    switch (action_type) {
    case RegisterActionType::Swap:
      ingress.indent();
      ingress << "out_value = value;\n";
      ingress.indent();
      ingress << "value = " << operand << ";\n";
      break;
    case RegisterActionType::AddValueAndReturnOldValue:
      ingress.indent();
      ingress << "out_value = value;\n";
      ingress.indent();
      ingress << "value = value + " << operand << ";\n";
      break;
    default: {
      const bool is_min = action_type == RegisterActionType::MinValue;
      ingress.indent();
      ingress << "if (" << operand << (is_min ? " < " : " > ") << "value) {\n";
      ingress.inc();
      ingress.indent();
      ingress << "value = " << operand << ";\n";
      ingress.dec();
      ingress.indent();
      ingress << "}\n";
      ingress.indent();
      ingress << "out_value = value;\n";
    } break;
    }

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::Increment: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value) {\n";

    ingress.inc();
    ingress.indent();
    ingress << "value = value + 1;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::AddValue: {
    assert_or_panic(extras.has_value() && extras->external_var.has_value(), "Expected an increment value");

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "value = value + " << extras->external_var.value() << ";\n";
    ingress.indent();
    ingress << "out_value = value;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::Decrement: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value) {\n";

    ingress.inc();
    ingress.indent();
    ingress << "value = value - 1;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::SetToOne: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value) {\n";

    ingress.inc();
    ingress.indent();
    ingress << "value = 1;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::SetToOneAndReturnOldValue: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = value;\n";
    ingress.indent();
    ingress << "value = 1;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::ConditionalSetToOneAndReturnOldValue: {
    assert_or_panic(extras.has_value() && extras->extra_condition.has_value(), "Expected a condition for SetToOneAndReturnOldValue register action");

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = value;\n";

    ingress.indent();
    ingress << "if (" << transpiler.transpile(extras->extra_condition.value()) << ") {\n";
    ingress.inc();
    ingress.indent();
    ingress << "value = 1;\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::IncrementAndReturnNewValue: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "value = value + 1;\n";
    ingress.indent();
    ingress << "out_value = value;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::ConditionalIncrementAndReturnOldValue: {
    assert_or_panic(extras.has_value() && extras->extra_condition.has_value(), "Expected a condition for SetToOneAndReturnOldValue register action");

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = value;\n";

    ingress.indent();
    ingress << "if (" << transpiler.transpile(extras->extra_condition.value(), TRANSPILER_OPT_NO_OPTION, extras->temporary_transpilations) << ") {\n";
    ingress.inc();
    ingress.indent();
    ingress << "value = value + 1;\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::ReadConditionalWrite: {
    assert_or_panic(extras.has_value() && extras->extra_condition.has_value(), "Expected a condition for SetToOneAndReturnOldValue register action");
    assert_or_panic(extras.has_value() && extras->write_value.has_value(), "Expected a write value for SetToOneAndReturnOldValue register action");

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = value;\n";

    ingress.indent();
    ingress << "if ("
            << (extras->extra_condition_code.has_value()
                    ? extras->extra_condition_code.value()
                    : transpiler.transpile(extras->extra_condition.value(), TRANSPILER_OPT_NO_OPTION, extras->temporary_transpilations))
            << ") {\n";
    ingress.inc();
    ingress.indent();
    ingress << "value = " << transpiler.transpile(extras->write_value.value(), TRANSPILER_OPT_NO_OPTION, extras->temporary_transpilations) << ";\n";
    ingress.dec();
    ingress.indent();
    if (extras->else_write_value.has_value()) {
      ingress << "} else {\n";
      ingress.inc();
      ingress.indent();
      ingress << "value = " << transpiler.transpile(extras->else_write_value.value(), TRANSPILER_OPT_NO_OPTION, extras->temporary_transpilations)
              << ";\n";
      ingress.dec();
      ingress.indent();
    }
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::ReadConditionalWriteReturnOther: {
    assert_or_panic(extras.has_value() && extras->extra_condition.has_value(), "Expected a condition for ReadConditionalWriteReturnOther");
    assert_or_panic(extras.has_value() && extras->write_value.has_value(), "Expected a write value for ReadConditionalWriteReturnOther");

    // Keep the winner in the register and return the displaced "shadow" = the smaller
    // of the stored value and the candidate. A single-value register can't do this (the
    // return would come from the register value in one branch and the candidate in the
    // other -- incompatible outputs on one ALU), so use a {lo = kept max, hi = shadow}
    // pair and always return `hi`. The stored
    // value is read as `in_value.lo` (captured before the conditional writes).
    const code_t pair_type                                        = register_pair_type(reg);
    std::map<klee::ref<klee::Expr>, code_t> paired_transpilations = extras->temporary_transpilations;
    for (auto &[expr, name] : paired_transpilations) {
      if (name == "value") {
        name = "in_value.lo";
      }
    }
    const code_t cond_code  = transpiler.transpile(extras->extra_condition.value(), TRANSPILER_OPT_NO_OPTION, paired_transpilations);
    const code_t write_code = transpiler.transpile(extras->write_value.value(), TRANSPILER_OPT_NO_OPTION, paired_transpilations);

    ingress.indent();
    ingress << "void apply(inout " << pair_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << pair_type << " in_value = value;\n";
    ingress.indent();
    ingress << "if (" << cond_code << ") {\n";
    ingress.inc();
    ingress.indent();
    ingress << "value.lo = " << write_code << ";\n";
    ingress.indent();
    ingress << "value.hi = in_value.lo;\n";
    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();
    ingress.indent();
    ingress << "value.lo = in_value.lo;\n";
    ingress.indent();
    ingress << "value.hi = " << write_code << ";\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    ingress.indent();
    ingress << "out_value = value.hi;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::CalculateDiff: {
    const code_t value_cmp = action_name + "_cmp";

    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = " << value_cmp << " - value;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::SampleEveryFourth: {
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "out_value = 0;\n";

    ingress.indent();
    ingress << "if (value < 3) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "value = value + 1;\n";

    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();

    ingress.indent();
    ingress << "value = 0;\n";
    ingress.indent();
    ingress << "out_value = 1;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::QueryTimestamp: {
    ingress.indent();
    ingress << "void apply(inout bit<32> alarm, out bool was_alive) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "if (meta.time > alarm) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "was_alive = false;\n";

    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();

    ingress.indent();
    ingress << "was_alive = true;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::QueryAndRefreshTimestamp: {
    assert_or_panic(extras.has_value() && extras->extra_constant.has_value(), "Expected a global variable for the timeout value");
    ingress.indent();
    ingress << "void apply(inout bit<32> alarm, out bool was_alive) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "if (meta.time > alarm) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "was_alive = false;\n";

    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();

    ingress.indent();
    ingress << "was_alive = true;\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.indent();
    ingress << "alarm = meta.time + " << extras->extra_constant.value() << ";\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::ClaimIfStale: {
    assert_or_panic(extras.has_value() && extras->external_var.has_value(), "Expected the deadline the stamp is compared with");
    ingress.indent();
    ingress << "void apply(inout bit<32> stamp, out bool claimed) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "if (stamp < " << extras->external_var.value() << ") {\n";
    ingress.inc();

    ingress.indent();
    ingress << "claimed = true;\n";
    ingress.indent();
    ingress << "stamp = meta.time;\n";

    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();

    ingress.indent();
    ingress << "claimed = false;\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  case RegisterActionType::IncOrSwap:
    panic("An inc-or-swap action is declared by transpile_inc_or_swap_action_decl");
    break;
  case RegisterActionType::CheckValue: {
    assert_or_panic(extras.has_value() && extras->external_var.has_value(), "Expected a global variable for crosschecking the value");
    ingress.indent();
    ingress << "void apply(inout " << value_type << " curr_value, out bit<8> match) {\n";
    ingress.inc();

    ingress.indent();
    ingress << "if (curr_value == " << extras->external_var.value() << ") {\n";
    ingress.inc();

    ingress.indent();
    ingress << "match = 1;\n";
    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();

    ingress.indent();
    ingress << "match = 0;\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  } break;
  }

  ingress.dec();
  ingress.indent();
  ingress << "};\n";

  ingress << "\n";
}

code_t TofinoSynthesizer::crc_polynomial_args(const crc32_config_t &poly) {
  // CRCPolynomial<bit<32>>(coeff, reversed, msb, extended, init, xor). A crc32_config_t maps onto
  // TNA's extern as: coeff = normal-form polynomial, reversed = reflected input and output, init
  // and xor as given; msb and extended stay false so that a Hash<bit<W>> is the low W bits of the
  // 32-bit CRC, exactly what the controllers' software hashers index with (tofino/experiments/crc-polynomials).
  return Transpiler::transpile_literal(poly.coeff, 32, true) + ", " + (poly.reversed ? "true" : "false") + ", false, false, " +
         Transpiler::transpile_literal(poly.init, 32, true) + ", " + Transpiler::transpile_literal(poly.xor_out, 32, true);
}

void TofinoSynthesizer::transpile_hash_decl(const Hash *hash, const std::vector<std::pair<code_t, code_t>> &symmetric) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  if (declared_ds.find(hash->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(hash->id);

  if (hash->size > 32) {
    panic("Hash size too large: %u", hash->size);
  }

  // The IEEE polynomial is TNA's built-in CRC32; any other entry of the bank is a custom polynomial.
  const crc32_config_t &poly = hash->polynomial;
  const crc32_config_t &ieee = CRC32_BANK[0];
  const bool builtin         = poly.coeff == ieee.coeff && poly.reversed == ieee.reversed && poly.init == ieee.init && poly.xor_out == ieee.xor_out;

  code_t hash_algo = "HashAlgorithm_t.CRC32";
  if (!builtin) {
    const code_t poly_id = hash->id + "_poly";
    ingress.indent();
    ingress << "CRCPolynomial<bit<32>>(" << crc_polynomial_args(poly) << ") " << poly_id << "; // " << poly.name << "\n";
    hash_algo = "HashAlgorithm_t.CUSTOM, " + poly_id;
  }

  // bf-p4c feeds each pair's two fields through the same positions of the CRC's input, so the
  // hash is that of the pair's XOR: libnf's hash_obj_symmetric.
  for (const auto &[a, b] : symmetric) {
    ingress.indent();
    ingress << "@symmetric(\"" << a << "\", \"" << b << "\")\n";
  }
  ingress.indent();
  ingress << "Hash<";
  ingress << TofinoSynthesizer::Transpiler::type_from_size(hash->size);
  ingress << ">(" << hash_algo << ")";
  ingress << " ";
  ingress << hash->id;
  ingress << ";\n";
}

void TofinoSynthesizer::transpile_hash_calculation(const Hash *hash, const std::vector<code_t> &inputs, code_t &hash_calculator, code_t &output_hash,
                                                   bool output_declared) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  if (!output_declared) {
    output_hash = hash->id + "_value";

    ingress.indent();
    ingress << Transpiler::type_from_size(hash->size) << " " << output_hash << ";\n";
  }

  coder_t hash_calculation_body;

  hash_calculation_body.indent();
  hash_calculation_body << output_hash << " = " << hash->id << ".get({\n";

  hash_calculation_body.inc();

  for (size_t i = 0; i < inputs.size(); i++) {
    const code_t &input = inputs[i];
    hash_calculation_body.indent();
    hash_calculation_body << input;
    if (i != inputs.size() - 1) {
      hash_calculation_body << ",";
    }
    hash_calculation_body << "\n";
  }

  hash_calculation_body.indent();
  hash_calculation_body << "});\n";

  hash_calculator = hash->id + "_calc";
  transpile_action_decl(hash_calculator, hash_calculation_body.split_lines());
}

void TofinoSynthesizer::transpile_fcfs_ct_hash_calculation(const Hash *hash, const std::vector<code_t> &inputs, const var_t &fcfs_ct_value,
                                                           code_t &hash_calculator, code_t &output_hash) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  output_hash = hash->id + "_value";

  ingress.indent();
  ingress << Transpiler::type_from_size(hash->size) << " " << output_hash << ";\n";

  coder_t hash_calculation_body;

  hash_calculation_body.indent();
  hash_calculation_body << output_hash << " = " << hash->id << ".get({\n";

  hash_calculation_body.inc();

  for (size_t i = 0; i < inputs.size(); i++) {
    const code_t &input = inputs[i];
    hash_calculation_body.indent();
    hash_calculation_body << input;
    if (i != inputs.size() - 1) {
      hash_calculation_body << ",";
    }
    hash_calculation_body << "\n";
  }

  hash_calculation_body.indent();
  hash_calculation_body << "});\n";

  hash_calculation_body.indent();
  hash_calculation_body << fcfs_ct_value.get_slice(0, hash->size).name << " = " << output_hash << ";\n";

  hash_calculator = hash->id + "_calc";
  transpile_action_decl(hash_calculator, hash_calculation_body.split_lines());
}

void TofinoSynthesizer::transpile_digest_decl(const Digest *digest) {
  coder_t &ingress_deparser = get(MARKER_INGRESS_DEPARSER);
  coder_t &custom_headers   = get(MARKER_CUSTOM_HEADERS);

  if (declared_ds.find(digest->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(digest->id);

  const code_t digest_hdr = digest->id + "_hdr";

  custom_headers.indent();
  custom_headers << "header " << digest_hdr << " {\n";
  custom_headers.inc();

  for (size_t i = 0; i < digest->fields.size(); i++) {
    custom_headers.indent();
    custom_headers << Transpiler::type_from_size(digest->fields[i]);
    custom_headers << " ";
    custom_headers << "data" + std::to_string(i);
    custom_headers << ";\n";
  }

  custom_headers.dec();
  custom_headers.indent();
  custom_headers << "}\n";
  custom_headers << "\n";

  ingress_deparser.indent();
  ingress_deparser << "Digest<" << digest_hdr << ">() " << digest->id << ";\n";
}

void TofinoSynthesizer::transpile_fcfs_ct_decl(const FCFSCachedTable *fcfs_ct, const EPNode *ep_node) {
  if (declared_ds.find(fcfs_ct->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(fcfs_ct->id);

  const fcfs_ct_internals_t fcfs_ct_internals = fcfs_ct_get_internals(fcfs_ct);

  for (const Hash &hash : fcfs_ct->hashes) {
    transpile_hash_decl(&hash);
  }

  transpile_register_decl(&fcfs_ct->reg_liveness);
  transpile_register_action_decl(&fcfs_ct->reg_liveness, fcfs_ct_internals.liveness_query, RegisterActionType::QueryTimestamp);
  transpile_register_action_decl(&fcfs_ct->reg_liveness, fcfs_ct_internals.liveness_query_and_refresh, RegisterActionType::QueryAndRefreshTimestamp,
                                 register_action_extras_t{
                                     .external_var             = {},
                                     .extra_constant           = 16384, // 1s
                                     .extra_condition          = {},
                                     .write_value              = {},
                                     .temporary_transpilations = {},
                                 });

  for (size_t key_idx = 0; key_idx < fcfs_ct->cache_keys.size(); key_idx++) {
    const Register &reg_key = fcfs_ct->cache_keys.at(key_idx);
    transpile_register_decl(&reg_key);
    for (RegisterActionType action_type : reg_key.actions) {
      register_action_extras_t extras;
      extras.external_var = fcfs_ct_internals.keys.at(key_idx).name;
      transpile_register_action_decl(&reg_key, fcfs_ct_internals.keys_reg_actions.at({reg_key.id, action_type}), action_type, extras);
    }
  }

  transpile_punt_gate_decl(&fcfs_ct->reg_punt_gate, fcfs_ct_internals.punt_gate_claim);
}

void TofinoSynthesizer::transpile_fcfs_cs_decl(const FCFSCachedSet *fcfs_cs, const EPNode *ep_node) {
  if (declared_ds.find(fcfs_cs->id) != declared_ds.end()) {
    return;
  }

  declared_ds.insert(fcfs_cs->id);

  const fcfs_cs_internals_t fcfs_cs_internals = fcfs_cs_get_internals(fcfs_cs);

  for (const Hash &hash : fcfs_cs->hashes) {
    transpile_hash_decl(&hash);
  }

  transpile_register_decl(&fcfs_cs->reg_liveness);
  transpile_register_action_decl(&fcfs_cs->reg_liveness, fcfs_cs_internals.liveness_query, RegisterActionType::QueryTimestamp);
  transpile_register_action_decl(&fcfs_cs->reg_liveness, fcfs_cs_internals.liveness_query_and_refresh, RegisterActionType::QueryAndRefreshTimestamp,
                                 register_action_extras_t{
                                     .external_var             = {},
                                     .extra_constant           = 16384, // 1s
                                     .extra_condition          = {},
                                     .write_value              = {},
                                     .temporary_transpilations = {},
                                 });

  for (size_t key_idx = 0; key_idx < fcfs_cs->cache_keys.size(); key_idx++) {
    const Register &reg_key = fcfs_cs->cache_keys.at(key_idx);
    transpile_register_decl(&reg_key);
    for (RegisterActionType action_type : reg_key.actions) {
      register_action_extras_t extras;
      extras.external_var = fcfs_cs_internals.keys.at(key_idx).name;
      transpile_register_action_decl(&reg_key, fcfs_cs_internals.keys_reg_actions.at({reg_key.id, action_type}), action_type, extras);
    }
  }

  transpile_punt_gate_decl(&fcfs_cs->reg_punt_gate, fcfs_cs_internals.punt_gate_claim);
}

void TofinoSynthesizer::transpile_punt_gate_decl(const Register *reg, const code_t &claim_action) {
  if (!punt_gate_declared) {
    punt_gate_declared = true;
    code_template.get(MARKER_INGRESS_METADATA) << "  bit<32> punt_deadline; // meta.time minus the punt gate's window\n";
    coder_t &apply_start = code_template.get(MARKER_INGRESS_APPLY_START);
    apply_start.indent();
    apply_start << "meta.punt_deadline = meta.time - " << TofinoModuleFactory::FCFS_CACHE_PUNT_GATE_TICKS << ";\n";
  }

  transpile_register_decl(reg);
  transpile_register_action_decl(reg, claim_action, RegisterActionType::ClaimIfStale,
                                 register_action_extras_t{
                                     .external_var             = "meta.punt_deadline",
                                     .extra_constant           = {},
                                     .extra_condition          = {},
                                     .write_value              = {},
                                     .temporary_transpilations = {},
                                 });
}

code_t TofinoSynthesizer::declare_punt_gate_var(coder_t &ingress_apply, const EPNode *ep_node) {
  // At control scope, as the key match counters: the gate's action assigns it.
  coder_t &ingress      = get(MARKER_INGRESS_CONTROL);
  const code_t punt_var = create_unique_name("punt_allowed");
  ingress.indent();
  ingress << "bool " << punt_var << " = true;\n";
  punt_gate_vars[ep_node->get_id()] = punt_var;
  return punt_var;
}

void TofinoSynthesizer::transpile_punt_gate_claim(const code_t &claim_action, const code_t &hash_value, const code_t &punt_var,
                                                  const EPNode *ep_node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  // Its own action, as the key checks: a register executed at a computed index must not have a
  // constant-bearing statement fused into it (emit_register_execute).
  const code_t action_name = create_unique_name("punt_gate_" + std::to_string(ep_node->get_id()));
  coder_t action_body;
  action_body.indent();
  action_body << punt_var << " = " << claim_action << ".execute(" << hash_value << ");\n";
  transpile_action_decl(action_name, action_body.split_lines());

  ingress_apply.indent();
  ingress_apply << "else {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << action_name << "();\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";
}

code_t TofinoSynthesizer::var_t::get_type() const { return force_bool ? "bool" : TofinoSynthesizer::Transpiler::type_from_size(size); }

bool TofinoSynthesizer::var_t::is_bool() const { return force_bool || (!expr.isNull() && is_conditional(expr)); }

void TofinoSynthesizer::var_t::declare(coder_t &coder, std::optional<code_t> assignment) const {
  coder.indent();
  coder << get_type();
  coder << " ";
  coder << get_stem();
  if (assignment.has_value()) {
    coder << " = ";
    coder << *assignment;
  }
  coder << ";\n";
}

TofinoSynthesizer::var_t TofinoSynthesizer::var_t::get_slice(bits_t offset, bits_t slice_size, transpiler_opt_t opt) const {
  assert(offset + slice_size <= size && "Invalid slice");

  bits_t lo;
  bits_t hi;

  if (!is_header_field && !is_buffer) {
    lo = offset;
    hi = offset + slice_size - 1;
  } else {
    lo = size - (offset + slice_size);
    hi = size - offset - 1;
  }

  const code_t slice_name = name + "[" + std::to_string(hi) + ":" + std::to_string(lo) + "]";

  klee::ref<klee::Expr> slice_expr = expr;
  if (!expr.isNull()) {
    slice_expr = solver_toolbox.exprBuilder->Extract(expr, offset, slice_size);
  }

  var_t slice(original_name, original_expr, original_size, slice_name, slice_expr, slice_size, force_bool, is_header_field, is_buffer);
  slice.holds_bytes = holds_bytes;
  return slice;
}

code_t TofinoSynthesizer::var_t::get_stem() const {
  size_t pos = name.find_last_of('.');
  if (pos == std::string::npos) {
    return name;
  }
  return name.substr(pos + 1);
}

code_t TofinoSynthesizer::var_t::flatten_name() const {
  const std::vector<char> forbidden_chars{'(', ')'};

  bool found_forbidden_char = false;
  for (char c : forbidden_chars) {
    if (name.find(c) != std::string::npos) {
      found_forbidden_char = true;
      break;
    }
  }

  if (!found_forbidden_char) {
    return get_stem();
  }

  const std::vector<char> escape_chars{'(', ')', '.'};
  code_t flat_name = name;
  for (char c : escape_chars) {
    std::replace(flat_name.begin(), flat_name.end(), c, '_');
  }

  return flat_name;
}

std::vector<code_t> TofinoSynthesizer::var_t::split_by_dot() const {
  std::vector<code_t> subnames;

  code_t name_copy = original_name;
  while (true) {
    const size_t pos     = name_copy.find('.');
    const code_t subname = name_copy.substr(0, pos);
    subnames.push_back(subname);
    name_copy = name_copy.substr(pos + 1);
    if (name_copy.find('.') == std::string::npos) {
      subnames.push_back(name_copy);
      break;
    }
  }

  return subnames;
}

std::string TofinoSynthesizer::var_t::to_string() const {
  std::stringstream ss;
  ss << "var_t{";
  ss << "oname: " << original_name << ", ";
  ss << "oexpr: " << expr_to_string(original_expr, true) << ", ";
  ss << "osize: " << original_size << ", ";
  ss << "name: " << name << ", ";
  ss << "expr: " << expr_to_string(expr, true) << ", ";
  ss << "size: " << size << ", ";
  ss << "force_bool: " << force_bool << ", ";
  ss << "is_header_field: " << is_header_field << ", ";
  ss << "is_buffer: " << is_buffer;
  ss << "}";
  return ss.str();
}

void TofinoSynthesizer::Stack::push(const var_t &var, bool allow_duplicated) {
  if (!allow_duplicated && names.contains(var.name)) {
    return;
  }
  frames.push_back(var);
  names.insert(var.name);
}

void TofinoSynthesizer::Stack::push(const Stack &stack) {
  for (const var_t &var : stack.frames) {
    push(var);
  }
}

void TofinoSynthesizer::Stack::clear() {
  frames.clear();
  names.clear();
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::get_exact(klee::ref<klee::Expr> expr) const {
  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;
    if (!var.expr.isNull() && solver_toolbox.are_exprs_always_equal(var.expr, expr)) {
      return var;
    }
  }

  return {};
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::get_exact_hdr(klee::ref<klee::Expr> expr) const {
  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;
    if (var.is_header_field && !var.expr.isNull() && solver_toolbox.are_exprs_always_equal(var.expr, expr)) {
      return var;
    }
  }

  return {};
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::get(const code_t &name) const {
  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;
    if (var.name == name) {
      return var;
    }
  }

  return {};
}

bool TofinoSynthesizer::Stack::set_var_expr(const code_t &name, klee::ref<klee::Expr> expr) {
  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    var_t &var = *var_it;
    if (var.name == name) {
      var.expr = expr;
      return true;
    }
  }

  return false;
}

// A network-order read spanning several consecutive header fields of this frame (an NF
// byte-swapping its little-endian read of them, as for a hash input): their concatenation,
// which holds exactly those bytes in that order, as a var of its own.
std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::compose_hdr_fields(klee::ref<klee::Expr> expr) const {
  if (expr->getWidth() <= 8) {
    return {};
  }
  const std::optional<LibCore::consecutive_bytes_t> target = LibCore::get_consecutive_bytes(expr);
  if (!target) {
    return {};
  }

  std::vector<code_t> field_names;
  u32 next = target->lo;
  while (next <= target->hi) {
    bool found = false;
    for (const var_t &var : frames) {
      if (!var.is_header_field || var.expr.isNull()) {
        continue;
      }
      const std::optional<LibCore::consecutive_bytes_t> bytes = LibCore::get_consecutive_bytes(var.expr);
      if (bytes && !bytes->network_order && bytes->array == target->array && bytes->lo == next && bytes->hi <= target->hi) {
        field_names.push_back(var.name);
        next  = bytes->hi + 1;
        found = true;
        break;
      }
    }
    if (found) {
      continue;
    }

    // No field starts here. Since fields are coalesced to their natural width, a read can begin or
    // end inside one -- bytes 10..11 of a TCP header are the last byte of the acknowledgement
    // number and the first of the offset -- so take the part of the containing field that the read
    // needs. A P4 header field is network order, byte 0 at the top, so the slice counts down.
    for (const var_t &var : frames) {
      if (!var.is_header_field || var.expr.isNull() || var.is_slice()) {
        continue;
      }
      const std::optional<LibCore::consecutive_bytes_t> bytes = LibCore::get_consecutive_bytes(var.expr);
      if (!bytes || bytes->network_order || bytes->array != target->array || next < bytes->lo || next > bytes->hi) {
        continue;
      }
      const u32 end      = std::min(bytes->hi, target->hi);
      const bits_t width = (bytes->hi - bytes->lo + 1) * 8;
      // A P4 header field holds its bytes in wire order whichever way the NF read it: byte `lo` at
      // the top, so the run counts down from the width.
      const bits_t high = width - 1 - (next - bytes->lo) * 8;
      const bits_t low  = width - (end - bytes->lo + 1) * 8;
      field_names.push_back(var.name + "[" + std::to_string(high) + ":" + std::to_string(low) + "]");
      next  = end + 1;
      found = true;
      break;
    }

    if (!found) {
      return {};
    }
  }
  if (field_names.empty()) {
    return {};
  }

  // The pieces were gathered by increasing address and stay in it for a host-order read too: a
  // read spanning several fields is a table key or a hash input, whose bytes meet the ones the
  // controller installs in memory order (HashObj feeds the hash unit the same way). A single
  // field's host-order read is the field itself, so this is what the one-field case already does.
  // Reversed, as a host-order value read as a number would want, the classifier's key was
  // dst ++ src against a controller entry of src, dst, and the fast path never hit.

  // One field covering the whole range is the common case now that adjacent fields are coalesced
  // at their natural width: a P4 header field holds its bytes in wire order, so the network-order
  // read *is* that field, with no concatenation to build.
  code_t name;
  if (field_names.size() == 1) {
    name = field_names[0];
  } else {
    name = "(";
    for (size_t i = 0; i < field_names.size(); i++) {
      name += (i > 0 ? " ++ " : "") + field_names[i];
    }
    name += ")";
  }
  return var_t(name, expr, expr->getWidth(), /*force_bool=*/false, /*is_header_field=*/true, /*is_buffer=*/false);
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::get(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const {
  if (std::optional<var_t> var = get_exact(expr)) {
    return var;
  }

  // No point in looking for a slice if the expression is 1 bit.
  if (expr->getWidth() == 1) {
    return {};
  }

  if (std::optional<var_t> var = compose_hdr_fields(expr)) {
    return var;
  }

  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;

    if (var.expr.isNull()) {
      continue;
    }

    const bits_t expr_size = expr->getWidth();
    const bits_t var_size  = var.size;

    if (expr_size > var_size) {
      continue;
    }

    for (bits_t offset = 0; offset + expr_size <= var_size; offset += 8) {
      klee::ref<klee::Expr> var_slice = solver_toolbox.exprBuilder->Extract(var.expr, offset, expr_size);

      if (!solver_toolbox.are_exprs_always_equal(var_slice, expr)) {
        continue;
      }

      // The clock's expression is the whole 64-bit next_time while its field holds the 32 bits
      // [47:16] the parser keeps, and the BDD reads next_time[2:6] for next_time >> 16: a slice
      // at offset 16 is the field, one above it the field's slice 16 lower, one below it nothing.
      if (var.original_name == "meta.time" || var.original_name == EGRESS_TIME) {
        if (offset < 16) {
          continue;
        }
        const bits_t lo   = offset - 16;
        const bits_t hi   = lo + expr_size - 1;
        const code_t name = (lo == 0 && expr_size == 32) ? var.name : var.name + "[" + std::to_string(hi) + ":" + std::to_string(lo) + "]";
        return var_t(var.original_name, var.original_expr, var.original_size, name, expr, expr_size, false, var.is_header_field, false);
      }

      var_t slice = var.get_slice(offset, expr_size, opt);
      return slice;
    }
  }

  return {};
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::get_hdr(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const {
  if (std::optional<var_t> var = get_exact(expr)) {
    if (var->is_header_field) {
      return var;
    }
  }

  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;

    // A slot of the state header holding a temporary has no expression of its own.
    if (!var.is_header_field || var.expr.isNull()) {
      continue;
    }

    const bits_t expr_size = expr->getWidth();
    const bits_t var_size  = var.size;

    if (expr_size > var_size) {
      continue;
    }

    for (bits_t offset = 0; offset + expr_size <= var_size; offset += 8) {
      klee::ref<klee::Expr> var_slice = solver_toolbox.exprBuilder->Extract(var.expr, offset, expr_size);

      if (solver_toolbox.are_exprs_always_equal(var_slice, expr)) {
        var_t slice = var.get_slice(offset, expr_size, opt);
        return slice;
      }
    }
  }

  return {};
}

std::vector<TofinoSynthesizer::var_t> TofinoSynthesizer::Stack::get_all() const { return frames; }

void TofinoSynthesizer::Stacks::push() { stacks.emplace_back(); }

void TofinoSynthesizer::Stacks::pop() { stacks.pop_back(); }

void TofinoSynthesizer::Stacks::insert_front(const var_t &var, bool allow_duplicates) { stacks.front().push(var, allow_duplicates); }
void TofinoSynthesizer::Stacks::insert_front(const Stack &stack) { stacks.front().push(stack); }

void TofinoSynthesizer::Stacks::insert_back(const var_t &var, bool allow_duplicates) { stacks.back().push(var, allow_duplicates); }
void TofinoSynthesizer::Stacks::insert_back(const Stack &stack) { stacks.back().push(stack); }

TofinoSynthesizer::Stack TofinoSynthesizer::Stacks::squash() const {
  Stack squashed;
  for (const Stack &stack : stacks) {
    squashed.push(stack);
  }
  return squashed;
}

TofinoSynthesizer::Stack TofinoSynthesizer::Stacks::squash_hdrs_only() const {
  Stack squashed;
  for (const Stack &stack : stacks) {
    for (const var_t &var : stack.get_all()) {
      if (var.is_header_field) {
        squashed.push(var);
      }
    }
  }
  return squashed;
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stacks::get(const code_t &name) const {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get(name)) {
      return var;
    }
  }

  return {};
}

bool TofinoSynthesizer::Stacks::set_var_expr(const code_t &name, klee::ref<klee::Expr> expr) {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (stack_it->set_var_expr(name, expr)) {
      return true;
    }
  }

  return false;
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stacks::get(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get(expr, opt)) {
      return var;
    }
  }

  return {};
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stacks::get_hdr(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get_exact_hdr(expr)) {
      return var;
    }
  }

  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get_hdr(expr, opt)) {
      return var;
    }
  }

  return {};
}

std::optional<TofinoSynthesizer::var_t> TofinoSynthesizer::Stacks::get_exact_hdr(klee::ref<klee::Expr> expr) const {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get_exact_hdr(expr)) {
      return var;
    }
  }

  return {};
}

void TofinoSynthesizer::Stacks::clear() { stacks.clear(); }

std::vector<TofinoSynthesizer::Stack> TofinoSynthesizer::Stacks::get_all() const { return stacks; }

TofinoSynthesizer::TofinoSynthesizer(const EP *_ep, std::filesystem::path _out_file)
    : out_file(_out_file), code_template(std::filesystem::path(__FILE__).parent_path() / "Templates" / TEMPLATE_FILENAME,
                                         {
                                             {MARKER_CPU_HEADER, 1},
                                             {MARKER_RECIRC_HEADER, 1},
                                             {MARKER_CUSTOM_HEADERS, 0},
                                             {MARKER_INGRESS_HEADERS, 1},
                                             {MARKER_INGRESS_METADATA, 1},
                                             {MARKER_INGRESS_PARSER, 1},
                                             {MARKER_INGRESS_PARSER_DECLARATIONS, 1},
                                             {MARKER_INGRESS_PRAGMAS, 0},
                                             {MARKER_INGRESS_CONTROL, 1},
                                             {MARKER_INGRESS_CONTROL_APPLY, 3},
                                             {MARKER_INGRESS_CONTROL_APPLY_RECIRC, 3},
                                             {MARKER_INGRESS_DEPARSER, 1},
                                             {MARKER_INGRESS_DEPARSER_APPLY, 2},
                                             {MARKER_EGRESS_HEADERS, 1},
                                             {MARKER_EGRESS_METADATA, 1},
                                             {MARKER_EGRESS_STATE_HEADER, 0},
                                             {MARKER_INGRESS_EGRESS_STATE_FIELD, 1},
                                             {MARKER_EGRESS_EGRESS_STATE_FIELD, 1},
                                             {MARKER_INGRESS_EGRESS_DECISION, 2},
                                             {MARKER_EGRESS_PARSER_START, 2},
                                             {MARKER_EGRESS_PARSER, 1},
                                             {MARKER_EGRESS_CONTROL, 1},
                                             {MARKER_EGRESS_CONTROL_HELPERS, 1},
                                             {MARKER_EGRESS_CONTROL_APPLY, 2},
                                             {MARKER_EGRESS_DEPARSER, 1},
                                             {MARKER_EGRESS_DEPARSER_APPLY, 2},
                                             {MARKER_CONTROL_BLOCKS, 0},
                                             {MARKER_PARSE_RECIRC, 2},
                                             {MARKER_PARSE_CPU, 2},
                                             {MARKER_INGRESS_APPLY_START, 2},
                                             {MARKER_INGRESS_LEAVE, 2},
                                             {MARKER_INGRESS_FWD, 2},
                                             {MARKER_INGRESS_FWD_TO_CPU, 2},
                                             {MARKER_INGRESS_FWD_NF_DEV, 2},
                                             {MARKER_INGRESS_APPLY_AFTER_PASSES, 2},
                                         }),
      target_ep(_ep), transpiler(this) {}

coder_t &TofinoSynthesizer::get(const std::string &marker) {
  // Past a SendToEgress the plan runs in the other pipeline. Redirecting here rather than at
  // every call site means the existing emission code needs no changes to work in egress.
  if (in_egress) {
    if (marker == MARKER_INGRESS_CONTROL_APPLY) {
      return active_egress_code_path ? egress_coders[*active_egress_code_path] : code_template.get(MARKER_EGRESS_CONTROL_APPLY);
    }
    if (marker == MARKER_INGRESS_CONTROL) {
      return code_template.get(MARKER_EGRESS_CONTROL);
    }
    if (marker == MARKER_INGRESS_METADATA) {
      return code_template.get(MARKER_EGRESS_METADATA);
    }
  }
  if (marker == MARKER_INGRESS_CONTROL_APPLY && active_recirc_code_path) {
    return recirc_coders[*active_recirc_code_path];
  }
  return code_template.get(marker);
}

size_t TofinoSynthesizer::recirc_slot_for(const code_t &name, const code_t &slot_kind) {
  size_t slot;
  auto owned_it = recirc_slot_by_name.find(name);
  if (owned_it != recirc_slot_by_name.end() && owned_it->second.first == slot_kind) {
    slot = owned_it->second.second;
  } else {
    std::set<size_t> &owned = recirc_slots_owned[slot_kind];
    do {
      slot = recirc_slot_next[slot_kind]++;
    } while (owned.contains(slot));
    owned.insert(slot);
    recirc_slot_by_name[name] = {slot_kind, slot};
  }
  recirc_slots_used[slot_kind] = std::max(recirc_slots_used[slot_kind], slot + 1);
  return slot;
}

size_t TofinoSynthesizer::egress_slot_for(const code_t &name, const code_t &slot_kind) {
  // A name keeps its slot from crossing to crossing (an egress block shared by several crossings
  // reads one field); a new name takes the lowest slot no name of *this* crossing holds: the
  // crossings are exclusive, so two values that never cross together share a slot. The names
  // holding a slot already are reserved ahead of the new ones (reserve_egress_slot).
  std::set<size_t> &taken = egress_slots_owned[slot_kind];
  size_t slot;
  auto owned_it = egress_slot_by_name.find(name);
  if (owned_it != egress_slot_by_name.end() && owned_it->second.first == slot_kind) {
    slot = owned_it->second.second;
  } else {
    slot = 0;
    while (taken.contains(slot)) {
      slot++;
    }
    egress_slot_by_name[name] = {slot_kind, slot};
  }
  taken.insert(slot);
  return slot;
}

void TofinoSynthesizer::reserve_egress_slot(const code_t &name) {
  if (auto owned_it = egress_slot_by_name.find(name); owned_it != egress_slot_by_name.end()) {
    egress_slots_owned[owned_it->second.first].insert(owned_it->second.second);
  }
}

std::unordered_set<std::string> TofinoSynthesizer::live_symbols_past(const EP *ep, const BDDNode *cut_node, const EPNode *next) const {
  std::unordered_set<std::string> live_symbols;
  const BDDNode *node = ep->get_bdd()->get_node_by_id(cut_node->get_id());
  node->visit_nodes([&live_symbols](const BDDNode *future_node) {
    for (const symbol_t &symbol : future_node->get_used_symbols().get()) {
      live_symbols.insert(symbol.name);
    }
    return BDDNodeVisitAction::Continue;
  });
  std::vector<const EPNode *> pending;
  if (next) {
    pending.push_back(next);
  }
  while (!pending.empty()) {
    const EPNode *future_ep_node = pending.back();
    pending.pop_back();
    if (const Module *future_module = future_ep_node->get_module()) {
      if (const BDDNode *module_node = future_module->get_node()) {
        for (const symbol_t &symbol : module_node->get_used_symbols().get()) {
          live_symbols.insert(symbol.name);
        }
      }
      if (future_module->get_type() == ModuleType::Tofino_SendToController) {
        for (const symbol_t &symbol : dynamic_cast<const Tofino::SendToController *>(future_module)->get_symbols().get()) {
          live_symbols.insert(symbol.name);
        }
      } else if (future_module->get_type() == ModuleType::Tofino_If) {
        for (const Tofino::If::condition_t &condition : dynamic_cast<const Tofino::If *>(future_module)->get_conditions()) {
          for (const std::string &name : symbol_t::get_symbols_names(condition.expr)) {
            live_symbols.insert(name);
          }
        }
      } else if (future_module->get_type() == ModuleType::Tofino_VectorRegisterModify) {
        for (const std::string &name :
             symbol_t::get_symbols_names(dynamic_cast<const Tofino::VectorRegisterModify *>(future_module)->get_operand())) {
          live_symbols.insert(name);
        }
      }
    }
    for (const EPNode *child : future_ep_node->get_children()) {
      pending.push_back(child);
    }
  }
  return live_symbols;
}

void TofinoSynthesizer::plan_value_homes(const EP *ep) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  const Pipeline &pipeline        = tofino_ctx->get_tna().pipeline;
  constexpr int INF               = 1 << 20;

  // The op whose variable holds an op's value: the original's, for an op that reused or was
  // unified with another path's.
  const auto canonical = [&](const std::string &op_id) -> std::string {
    if (const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id)) {
      if (Walk::enabled() && reuse->op.id != op_id) {
        std::cerr << "[canon] " << op_id << " -> " << reuse->op.id << " (a recorded reuse)\n";
      }
      return reuse->op.id;
    }
    if (const std::optional<klee::ref<klee::Expr>> theirs = tofino_ctx->get_output_alias(op_id)) {
      const std::optional<std::string> producer = tofino_ctx->get_producer(*theirs);
      assert(producer && "An output alias to a symbol no op produces");
      if (Walk::enabled() && *producer != op_id) {
        std::cerr << "[canon] " << op_id << " -> " << *producer << " (an output alias)\n";
      }
      return *producer;
    }
    return op_id;
  };
  const auto stage_of = [&](const std::string &op_id) -> int { return pipeline.get_placed_stage(tofino_ctx->find_compute_action(op_id)); };

  // An input of an ALU op that some compute value may hold: a materialized operand of the module
  // (by canonical op id) or a symbol, resolved to the op producing it on each path. `rotation` is
  // where the input's bits land in the result: 0 for an aligned op, the amount for a rotate or a
  // left shift, width - amount for a right shift or a cast of the top bits.
  struct source_t {
    std::string op_id;
    std::string symbol;
    unsigned rotation;
    // The symbol names the value an operand computes (source_of's both): the statement reads the
    // operand's word, and the symbol's producer is credited only to keep its slot from being
    // handed out, not because the word is read.
    bool symbol_is_alias = false;
  };
  // What a compute module defines: its own op (with the symbol it produces) and its temporaries.
  struct def_t {
    std::string op_id;         // Canonical.
    std::string symbol;        // The module's own output symbol; empty for a temporary.
    klee::ref<klee::Expr> out; // The canonical op's output (null for a temporary).
    bits_t width;
    bool clock_shift;              // The clock shifted right: kept as the 32 bits the data plane has (time_shift).
    std::vector<source_t> sources; // What an ALU op reads to write this one.
    std::string in_place_of;       // A shift rotate's or: written over the slot of this half of it (canonical op id).
  };
  // Whether the placed op runs in the hash unit, which reads its inputs with no alignment to keep.
  const auto in_hash_op = [&](const std::string &op_id) -> bool {
    for (const auto &[id, ds] : tofino_ctx->get_data_structures().get_data_per_id()) {
      const ComputeAction *action = dynamic_cast<const ComputeAction *>(ds);
      if (!action) {
        continue;
      }
      for (const compute_op_t &op : action->ops) {
        if (op.id == op_id) {
          return op.in_hash;
        }
      }
    }
    return false;
  };
  // The source an ALU op's input is, if it may be a compute value: a materialized operand of the
  // module, or a symbol (whose producer is a matter of the path: a path that reuses another's op
  // reads it by its own symbol).
  const auto source_of = [&](const std::vector<TofinoModuleFactory::compute_operand_t> &operands, klee::ref<klee::Expr> input,
                             unsigned rotation) -> std::optional<source_t> {
    for (const TofinoModuleFactory::compute_operand_t &operand : operands) {
      if (operand.expr->getWidth() != input->getWidth()) {
        continue;
      }
      if (solver_toolbox.are_exprs_always_equal(operand.expr, input) ||
          solver_toolbox.are_exprs_always_equal(tofino_ctx->apply_rewrites(operand.op_id, operand.expr), input)) {
        // Both, when the input also has a name: this operand computes the value, but the op that
        // names it may own a different slot, and the emitter reads the one that names it. Which
        // of the two it is depends on what sharing rewrote, so the reader is recorded against
        // both and the slot stays live for either. Over-reporting holds a slot longer than it
        // must; under-reporting hands a live slot to something else.
        std::string named;
        LibCore::is_readLSB(input, named);
        return source_t{canonical(operand.op_id), named, rotation, true};
      }
    }
    std::string symbol;
    if (LibCore::is_readLSB(input, symbol)) {
      return source_t{"", symbol, rotation};
    }
    return std::nullopt;
  };
  // The sources of an ALU expression: its inputs that may be compute values, each with the
  // rotation the op applies to it.
  const auto alu_sources = [&](const std::vector<TofinoModuleFactory::compute_operand_t> &operands,
                               klee::ref<klee::Expr> expr) -> std::vector<source_t> {
    std::vector<source_t> sources;
    if (expr.isNull()) {
      return sources;
    }
    const unsigned width = expr->getWidth();
    const auto add       = [&](klee::ref<klee::Expr> input, unsigned rotation) {
      // A cast of a field's top bits, (bit<w>)(f[hi:lo]), is emitted as f >> lo (operand_rhs).
      if (input->getKind() == klee::Expr::ZExt && input->getKid(0)->getKind() == klee::Expr::Extract) {
        const klee::ExtractExpr *extract = static_cast<const klee::ExtractExpr *>(input->getKid(0).get());
        if (extract->expr->getWidth() == width) {
          rotation = (rotation + width - extract->offset % width) % width;
          input    = extract->expr;
        }
      }
      if (const std::optional<source_t> source = source_of(operands, input, rotation)) {
        sources.push_back(*source);
      }
    };
    switch (expr->getKind()) {
    case klee::Expr::Add:
    case klee::Expr::Sub:
    case klee::Expr::And:
    case klee::Expr::Or:
    case klee::Expr::Xor:
      for (unsigned i = 0; i < expr->getNumKids(); i++) {
        add(expr->getKid(i), 0);
      }
      break;
    case klee::Expr::Shl:
      if (is_constant(expr->getKid(1))) {
        add(expr->getKid(0), solver_toolbox.value_from_expr(expr->getKid(1)) % width);
      }
      break;
    case klee::Expr::LShr:
      if (is_constant(expr->getKid(1))) {
        add(expr->getKid(0), (width - solver_toolbox.value_from_expr(expr->getKid(1)) % width) % width);
      }
      break;
    case klee::Expr::ZExt:
      add(expr, 0);
      break;
    default:
      break;
    }
    return sources;
  };
  std::unordered_map<const Module *, std::vector<def_t>> defs_cache; // defs_of asks the solver about operands; every path asks again.
  const auto defs_of = [&](const Module *module) -> const std::vector<def_t> & {
    auto cached_it = defs_cache.find(module);
    if (cached_it != defs_cache.end()) {
      return cached_it->second;
    }
    std::vector<def_t> defs;
    const auto own = [&](const std::string &op_id, klee::ref<klee::Expr> out) {
      std::string symbol;
      if (!out.isNull() && LibCore::is_readLSB(out, symbol)) {
        const std::string id                = canonical(op_id);
        klee::ref<klee::Expr> canonical_out = out;
        if (const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id)) {
          canonical_out = reuse->op.out.isNull() ? out : reuse->op.out;
        } else if (const std::optional<klee::ref<klee::Expr>> theirs = tofino_ctx->get_output_alias(op_id)) {
          canonical_out = *theirs;
        }
        defs.push_back({id, symbol, canonical_out, out->getWidth(), false, {}, ""});
      }
    };
    const auto temporaries = [&](const std::vector<TofinoModuleFactory::compute_operand_t> &operands) {
      for (const TofinoModuleFactory::compute_operand_t &operand : operands) {
        // An operand naming a value its path computed already (a rotate past a cut holding the op
        // before it inline) computes nothing: its reader reads that value, which lives to the read.
        if (tofino_ctx->is_own_path_reuse(operand.op_id)) {
          continue;
        }
        const std::string id = canonical(operand.op_id);
        defs.push_back({id, "", nullptr, operand.expr->getWidth(), false,
                        in_hash_op(id) ? std::vector<source_t>{} : alu_sources(operands, tofino_ctx->apply_rewrites(operand.op_id, operand.expr)),
                        ""});
      }
    };
    switch (module->get_type()) {
    case ModuleType::Tofino_ArithmeticOp: {
      const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
      temporaries(op->get_operands());
      own(op->get_op_id(), op->get_out());
      if (!defs.empty() && defs.back().op_id == canonical(op->get_op_id()) && !in_hash_op(defs.back().op_id)) {
        defs.back().sources = alu_sources(op->get_operands(), tofino_ctx->apply_rewrites(op->get_op_id(), op->get_value()));
      }
      // A shift of the clock by 16 or more: the data plane keeps 32 bits of it (emit_compute_run's
      // time_shift), so the slot is 32 bits wide whatever the symbol's width.
      klee::ref<klee::Expr> value = op->get_value();
      if (!defs.empty() && value->getKind() == klee::Expr::LShr && is_constant(value->getKid(1)) &&
          symbol_t::get_symbols_names(value->getKid(0)) == std::unordered_set<std::string>{ep->get_bdd()->get_time().name}) {
        defs.back().width       = 32;
        defs.back().clock_shift = true;
      }
    } break;
    case ModuleType::Tofino_RotateLeft: {
      const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
      temporaries(rot->get_operands());
      own(rot->get_op_id(), rot->get_out());
      if (!defs.empty() && defs.back().op_id == canonical(rot->get_op_id()) && !in_hash_op(defs.back().op_id)) {
        if (const auto source = source_of(rot->get_operands(), tofino_ctx->apply_rewrites(rot->get_op_id(), rot->get_x()), rot->get_amount())) {
          defs.back().sources.push_back(*source);
        }
      }
    } break;
    case ModuleType::Tofino_RotateLeftShifts: {
      const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
      temporaries(rot->get_operands());
      // Both halves place the input's bits where the rotate does; the or reads the halves aligned.
      std::vector<source_t> halves;
      if (const auto source = source_of(rot->get_operands(), tofino_ctx->apply_rewrites(rot->get_or_op_id(), rot->get_x()), rot->get_amount())) {
        halves.push_back(*source);
      }
      defs.push_back({canonical(rot->get_shl_op_id()), "", nullptr, rot->get_out()->getWidth(), false, halves, ""});
      defs.push_back({canonical(rot->get_shr_op_id()), "", nullptr, rot->get_out()->getWidth(), false, halves, ""});
      own(rot->get_or_op_id(), rot->get_out());
      if (!defs.empty() && defs.back().op_id == canonical(rot->get_or_op_id())) {
        defs.back().sources = {{canonical(rot->get_shl_op_id()), "", 0}, {canonical(rot->get_shr_op_id()), "", 0}};
        // `x = x | y` reads x before it writes it, in one action: the or takes its shl half's
        // slot, one word fewer at the stage where a shift rotate holds the most.
        defs.back().in_place_of = canonical(rot->get_shl_op_id());
      }
    } break;
    default:
      break;
    }
    return defs_cache.emplace(module, std::move(defs)).first->second;
  };
  const auto reads_of = [&](const Module *module) -> std::unordered_set<std::string> {
    std::unordered_set<std::string> reads;
    for (const symbol_t &symbol : module->get_node()->get_used_symbols().get()) {
      reads.insert(symbol.name);
    }
    if (module->get_type() == ModuleType::Tofino_SendToController) {
      for (const symbol_t &symbol : dynamic_cast<const Tofino::SendToController *>(module)->get_symbols().get()) {
        reads.insert(symbol.name);
      }
    }
    return reads;
  };

  // Every root-to-leaf path, the ones that reuse the fewest ops first: a shared action's slots
  // are fixed by the path that owns it, and the paths that call it work around them.
  std::vector<std::vector<const EPNode *>> paths;
  std::vector<const EPNode *> current;
  std::function<void(const EPNode *)> collect = [&](const EPNode *ep_node) {
    current.push_back(ep_node);
    if (ep_node->get_children().empty()) {
      paths.push_back(current);
    }
    for (const EPNode *child : ep_node->get_children()) {
      collect(child);
    }
    current.pop_back();
  };
  collect(ep->get_root());
  const auto reused_count = [&](const std::vector<const EPNode *> &path) {
    size_t n = 0;
    for (const EPNode *ep_node : path) {
      for (const def_t &def : defs_of(ep_node->get_module())) {
        n += tofino_ctx->get_compute_reuse(def.op_id).has_value() ? 1 : 0;
      }
    }
    return n;
  };
  std::stable_sort(paths.begin(), paths.end(), [&](const auto &a, const auto &b) { return reused_count(a) < reused_count(b); });

  // A value of one path, with its live range in the path's time: pass * STRIDE + stage. A cut
  // starts a new pass, and the state header is extracted again on its far side, so a value live
  // past a cut keeps its slot into the next pass.
  constexpr int STRIDE = 64;
  // The 32-bit words one gress may write or read in the chain: one PHV group's normal containers
  // (tofino/experiments/compute/README.md, "How many sliced fields fit").
  const tna_properties_t &properties = target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().tna_config.properties;
  const size_t WORD_BUDGET           = properties.phv_normal_containers_per_group;
  constexpr size_t MIN_WORD_BUDGET   = 8; // Four state words and four temporaries.
  struct value_t {
    def_t def;
    int from;
    int to;
    bool fixed;                                            // Its slot was set by an earlier path.
    bool egress;                                           // Defined in the egress: the pairs of words it writes and reads are the egress's.
    std::vector<std::pair<std::string, unsigned>> sources; // The values an ALU op reads to write this one (canonical op id, rotation).
    bool read_elsewhere = false;                           // A table, a gateway or a hand-off reads it too: no op writes over it in its last stage.
    int pass            = 0;                               // The pass defining it.
    int read_to         = -1;                              // Its last read by a statement that reads its word (no alias credit), on this path.
  };

  // The values a loop's iterations keep in one field (loop_key_t), by the ops producing them: one
  // slot for all of them. A field is named by its root op.
  std::unordered_map<std::string, std::string> field_parent;
  const std::function<std::string(const std::string &)> field_root = [&](const std::string &op_id) -> std::string {
    auto parent_it = field_parent.find(op_id);
    if (parent_it == field_parent.end() || parent_it->second == op_id) {
      return op_id;
    }
    const std::string root = field_root(parent_it->second);
    field_parent[op_id]    = root;
    return root;
  };
  std::unordered_map<std::string, std::vector<std::string>> field_members; // By root.
  {
    const auto producer_of = [&](klee::ref<klee::Expr> value) -> std::optional<std::string> {
      const std::optional<std::string> producer = tofino_ctx->get_producer(tofino_ctx->canonical_value(value));
      if (!producer) {
        std::cerr << "[homes] a value kept in a loop's shared field has no producer: " << expr_to_string(value, true) << "\n";
        return {};
      }
      return canonical(*producer);
    };
    for (const auto &[ours, theirs] : tofino_ctx->get_loop_field_shares()) {
      const std::optional<std::string> a = producer_of(ours);
      const std::optional<std::string> b = producer_of(theirs);
      if (!a || !b) {
        continue;
      }
      field_parent.try_emplace(*a, *a);
      field_parent.try_emplace(*b, *b);
      const std::string root_a = field_root(*a);
      const std::string root_b = field_root(*b);
      if (root_a != root_b) {
        field_parent[root_a] = root_b;
      }
    }
    // Words by role: every iteration of a loop keeps its values in the same words, as the ground
    // truth's SipRound keeps v0..v3 in four home words and its intermediates in four scratch ones.
    // A body op's word is a color of the body's values by live range within an iteration -- a state
    // value lives into the next iteration, up to its last read there -- so no two values sharing a
    // word are live at once in any iteration. A step writes the word of the state it changes; the
    // prefix leaves each state value in the word of its role.
    const loops_t &loops    = ep->get_ctx().get_loops(ep->get_bdd());
    const auto unite_fields = [&](const std::string &a, const std::string &b) {
      field_parent.try_emplace(a, a);
      field_parent.try_emplace(b, b);
      const std::string root_a = field_root(a);
      const std::string root_b = field_root(b);
      if (root_a != root_b) {
        field_parent[root_a] = root_b;
      }
    };
    std::unordered_set<std::string> handed_over;
    const std::function<void(const EPNode *)> find_handed_over = [&](const EPNode *ep_node) {
      if (const Tofino::SendToController *hand_off = dynamic_cast<const Tofino::SendToController *>(ep_node->get_module())) {
        for (const symbol_t &symbol : hand_off->get_symbols().get()) {
          if (const std::optional<std::string> producer = tofino_ctx->get_producer(tofino_ctx->canonical_value(symbol.expr))) {
            handed_over.insert(canonical(*producer));
          }
        }
      }
      for (const EPNode *child : ep_node->get_children()) {
        find_handed_over(child);
      }
    };
    find_handed_over(ep->get_root());
    std::set<std::pair<size_t, size_t>> computed_roles;
    std::map<std::pair<size_t, size_t>, std::string> role_word_op; // (body, color) -> an op of that word.
    const auto join_role = [&](size_t body, size_t body_op, size_t color, const std::string &op_id) {
      const std::string id = canonical(op_id);
      if (!computed_roles.contains({body, body_op}) || handed_over.contains(id)) {
        return;
      }
      const auto [role_it, first_of_word] = role_word_op.try_emplace({body, color}, id);
      if (!first_of_word) {
        unite_fields(role_it->second, id);
      }
    };
    // Live ranges are the plan's: an op's value is written at its action's stage in its pass and
    // read at its readers' (the same iteration's, or the next one's for a state value). Ops
    // consecutive in the body often share a stage, so the body's order alone would put a value in
    // the word its reader has not read yet.
    constexpr int ROLE_STRIDE = 64;
    std::unordered_map<bdd_node_id_t, int> node_pass; // A crossing or a recirculation starts the next pass; the cut's node is the far side's.
    const std::function<void(const EPNode *, int)> number_passes = [&](const EPNode *ep_node, int pass) {
      const Module *module = ep_node->get_module();
      const bool cut = module && (module->get_type() == ModuleType::Tofino_Recirculate || module->get_type() == ModuleType::Tofino_SendToEgress);
      if (module && module->get_node() && !cut) {
        node_pass.try_emplace(module->get_node()->get_id(), pass);
      }
      for (const EPNode *child : ep_node->get_children()) {
        number_passes(child, cut ? pass + 1 : pass);
      }
    };
    number_passes(ep->get_root(), 0);
    std::unordered_map<std::string, DS_ID> action_of_op;
    for (const auto &[id, ds] : tofino_ctx->get_data_structures().get_data_per_id()) {
      if (const ComputeAction *action = dynamic_cast<const ComputeAction *>(ds)) {
        for (const compute_op_t &placed : action->ops) {
          action_of_op.try_emplace(placed.id, id);
        }
      }
    }
    // The time an iteration's body op is computed at, if the plan computes it.
    const auto op_time = [&](const LibBDD::loop_t &loop, size_t b, bdd_node_id_t node) -> std::optional<int> {
      const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(ep->get_bdd()->get_node_by_id(node));
      const auto pass_it       = node_pass.find(node);
      if (!call || pass_it == node_pass.end()) {
        return {};
      }
      const std::string fn    = call->get_call().function_name;
      const std::string op_id = fn == loop.body[b].fn ? fn + "_" + std::to_string(node) : fn + "_" + std::to_string(node) + "_x";
      std::optional<DS_ID> action;
      if (const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id)) {
        action = reuse->action;
      } else if (const auto action_it = action_of_op.find(op_id); action_it != action_of_op.end()) {
        action = action_it->second;
      }
      const int stage = action ? pipeline.get_placed_stage(*action) : -1;
      if (stage < 0) {
        return {};
      }
      return pass_it->second * ROLE_STRIDE + stage;
    };
    // Two body ops conflict when a value of one is live while one of the other is, in any loop
    // with that body (each loop on its own path). A word is free again only past its last read.
    std::vector<std::set<std::pair<size_t, size_t>>> conflicts(loops.loops.size()); // By body.
    for (size_t l = 0; l < loops.loops.size(); l++) {
      const LibBDD::loop_t &loop = loops.loops[l];
      const size_t n             = loop.body.size();
      std::vector<std::vector<std::pair<int, int>>> live(n);
      for (size_t k = 0; k < loop.iterations.size(); k++) {
        for (size_t b = 0; b < n; b++) {
          const std::optional<int> written = loop.iterations[k][b] ? op_time(loop, b, *loop.iterations[k][b]) : std::nullopt;
          if (!written) {
            continue;
          }
          int last_read = *written;
          for (size_t j = 0; j < n; j++) {
            for (const LibBDD::loop_operand_t &operand : loop.body[j].operands) {
              if (operand.index != b) {
                continue;
              }
              size_t reader_iteration = k;
              switch (operand.kind) {
              case LibBDD::LoopOperandKind::Body:
                break;
              case LibBDD::LoopOperandKind::State:
                reader_iteration = k + 1;
                break;
              case LibBDD::LoopOperandKind::Outside:
                continue;
              }
              if (reader_iteration >= loop.iterations.size() || !loop.iterations[reader_iteration][j]) {
                continue;
              }
              if (const std::optional<int> read = op_time(loop, j, *loop.iterations[reader_iteration][j])) {
                last_read = std::max(last_read, *read);
              }
            }
          }
          live[b].emplace_back(*written, last_read);
          computed_roles.insert({loops.body_of[l], b});
        }
      }
      for (size_t i = 0; i < n; i++) {
        for (size_t j = i + 1; j < n; j++) {
          bool overlap = false;
          for (const auto &[from_i, to_i] : live[i]) {
            for (const auto &[from_j, to_j] : live[j]) {
              overlap |= from_i <= to_j && from_j <= to_i;
            }
          }
          if (overlap) {
            conflicts[loops.body_of[l]].insert({i, j});
          }
        }
      }
    }
    std::vector<std::vector<size_t>> colors(loops.loops.size());
    for (size_t l = 0; l < loops.loops.size(); l++) {
      if (loops.body_of[l] != l) {
        continue;
      }
      const size_t n = loops.loops[l].body.size();
      std::vector<size_t> degree(n, 0);
      for (const auto &[i, j] : conflicts[l]) {
        degree[i]++;
        degree[j]++;
      }
      std::vector<size_t> order(n);
      std::iota(order.begin(), order.end(), 0);
      std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return degree[a] > degree[b]; });
      colors[l].assign(n, std::numeric_limits<size_t>::max());
      for (const size_t i : order) {
        std::set<size_t> taken;
        for (const auto &[a, b] : conflicts[l]) {
          if (a == i && colors[l][b] != std::numeric_limits<size_t>::max()) {
            taken.insert(colors[l][b]);
          } else if (b == i && colors[l][a] != std::numeric_limits<size_t>::max()) {
            taken.insert(colors[l][a]);
          }
        }
        size_t color = 0;
        while (taken.contains(color)) {
          color++;
        }
        colors[l][i] = color;
      }
      if (Walk::enabled()) {
        std::cerr << "[homes] loop " << l << " body words by op (" << conflicts[l].size() << " conflicts):";
        for (size_t i = 0; i < n; i++) {
          std::cerr << " b" << i << "->w" << colors[l][i];
        }
        std::cerr << "\n";
      }
    }
    for (size_t l = 0; l < loops.loops.size(); l++) {
      const LibBDD::loop_t &loop       = loops.loops[l];
      const size_t body                = loops.body_of[l];
      const std::vector<size_t> &color = colors[body];
      for (const std::vector<std::optional<bdd_node_id_t>> &iteration : loop.iterations) {
        for (size_t b = 0; b < iteration.size(); b++) {
          const LibBDD::Call *call = iteration[b] ? dynamic_cast<const LibBDD::Call *>(ep->get_bdd()->get_node_by_id(*iteration[b])) : nullptr;
          if (!call) {
            continue;
          }
          const std::string node_id = std::to_string(*iteration[b]);
          const std::string fn      = call->get_call().function_name;
          // The node's own call, or an op a rotate holds inline (the rotate's operand op).
          join_role(body, b, color[b], fn == loop.body[b].fn ? fn + "_" + node_id : fn + "_" + node_id + "_x");
        }
      }
      for (const LibBDD::loop_step_t &step : loop.steps) {
        if (const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(ep->get_bdd()->get_node_by_id(step.node))) {
          join_role(body, step.state, color[step.state], call->get_call().function_name + "_" + std::to_string(step.node));
        }
      }
      for (const bdd_node_id_t node : loop.prefix) {
        const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(ep->get_bdd()->get_node_by_id(node));
        if (!call) {
          continue;
        }
        for (const symbol_t &symbol : call->get_local_symbols().get()) {
          const auto role_it = loops.roles.find(symbol.name);
          if (role_it != loops.roles.end() && std::find(loop.state.begin(), loop.state.end(), role_it->second) != loop.state.end()) {
            join_role(body, role_it->second, color[role_it->second], call->get_call().function_name + "_" + std::to_string(node));
          }
        }
      }
    }
    std::vector<std::string> ids;
    for (const auto &[op_id, parent] : field_parent) {
      ids.push_back(op_id);
    }
    std::sort(ids.begin(), ids.end());
    for (const std::string &op_id : ids) {
      field_members[field_root(op_id)].push_back(op_id);
    }
    if (Walk::enabled()) {
      for (const auto &[root, members] : field_members) {
        std::cerr << "[homes] one field for";
        for (const std::string &op_id : members) {
          std::cerr << " " << op_id;
        }
        std::cerr << "\n";
      }
    }
  }

  // Slot allocation for one path: linear scan by definition time, in the pool of the value's
  // width, around the slots an earlier path fixed and the ones shared actions write on this
  // path. A pool owns its slots; a new one takes the next index of its width.
  const auto allocate = [&](std::vector<value_t> &values, const std::vector<std::pair<std::string, int>> &foreign_writes) {
    std::stable_sort(values.begin(), values.end(), [](const value_t &a, const value_t &b) { return a.from < b.from; });
    struct slot_t {
      size_t index;
      int busy_until = -1;
      std::vector<std::pair<int, int>> fixed; // Ranges an earlier path's value or a shared action's write occupies.
    };
    // Every slot allocated so far, free at the start of this path: a path reuses the earlier
    // paths' slots before taking new ones.
    std::map<bits_t, std::vector<slot_t>> pools;
    for (const auto &[width, count] : state_slots_used) {
      for (size_t index = 0; index < count; index++) {
        pools[width].push_back(slot_t{index, -1, {}});
      }
    }
    const auto slot_index = [&](const std::string &op_id) -> std::optional<size_t> {
      auto found_it = slot_fields.find(op_id);
      if (found_it == slot_fields.end()) {
        return {};
      }
      const code_t &name = found_it->second.name;
      return std::stoul(name.substr(name.rfind('_') + 1));
    };
    const auto entry_of = [&](bits_t width, size_t index) -> slot_t & {
      std::vector<slot_t> &pool = pools[width];
      for (slot_t &slot : pool) {
        if (slot.index == index) {
          return slot;
        }
      }
      pool.push_back(slot_t{index, -1, {}});
      return pool.back();
    };
    // A word written from another word takes it at one rotation, always. bf-p4c places the words
    // of a sliced cluster one at a time and, for a source not yet placed, records where its slices
    // must sit relative to the destination; a source one op takes aligned (xor, add, move) and
    // another byte-rotated, into the same destination, asks for two positions at once, and the
    // destination becomes unplaceable ("would (conservatively) need to be aligned at the same
    // position in the same container", ActionPhvConstraints::check_and_generate_conditional_
    // constraints). Whether it bites depends on the placement order, so no such pair is made
    // (tofino/experiments/compute/README.md, scy-*-one.p4).
    const auto slot_name = [](bits_t width, size_t index) { return "hdr.st.s" + std::to_string(width) + "_" + std::to_string(index); };
    // The pairs a value's slot takes part in: its sources' slots as the ones it is written from,
    // and, for a value allocated after one of its readers (a path that reuses another's op is
    // planned before it), the readers' slots as the ones it is read into.
    struct pair_t {
      bool egress;
      code_t word;   // Empty: the value's own slot, to be chosen.
      code_t source; // Empty: the value's own slot.
      unsigned rotation;
    };
    const auto pairs_of = [&](const value_t &value) {
      std::vector<pair_t> pairs;
      for (const auto &[op_id, rotation] : value.sources) {
        auto found_it = slot_fields.find(op_id);
        if (found_it != slot_fields.end()) {
          pairs.push_back({value.egress, "", found_it->second.name, rotation});
        }
      }
      auto readers_it = slot_readers.find(value.def.op_id);
      if (readers_it != slot_readers.end()) {
        for (const auto &[reader, rotation, egress] : readers_it->second) {
          auto found_it = slot_fields.find(reader);
          if (found_it != slot_fields.end()) {
            pairs.push_back({egress, found_it->second.name, "", rotation});
          }
        }
      }
      return pairs;
    };
    const auto pair_key = [](const pair_t &pair, const code_t &own) {
      return std::make_tuple(pair.egress, pair.word.empty() ? own : pair.word, pair.source.empty() ? own : pair.source);
    };
    const auto compatible = [&](const std::vector<pair_t> &pairs, const code_t &own) {
      for (const pair_t &pair : pairs) {
        auto rot_it = slot_rotations.find(pair_key(pair, own));
        if (rot_it != slot_rotations.end() && rot_it->second != pair.rotation) {
          return false;
        }
      }
      return true;
    };
    const auto record_rotations = [&](const value_t &value, const code_t &name) {
      for (const pair_t &pair : pairs_of(value)) {
        slot_rotations[pair_key(pair, name)] = pair.rotation;
      }
      std::vector<code_t> &planned = planned_sources[value.def.op_id];
      for (const auto &[op_id, rotation] : value.sources) {
        planned_source_ops[value.def.op_id].push_back(op_id);
        auto found_it = slot_fields.find(op_id);
        if (found_it != slot_fields.end()) {
          planned.push_back(found_it->second.name);
        }
      }
    };
    for (const value_t &value : values) {
      if (value.fixed) {
        const code_t name = slot_fields.at(value.def.op_id).name;
        entry_of(value.def.width, *slot_index(value.def.op_id)).fixed.emplace_back(value.from, value.to);
        record_rotations(value, name);
        words_used.insert({value.egress, name});
        for (const auto &[op_id, rotation] : value.sources) {
          auto found_it = slot_fields.find(op_id);
          if (found_it != slot_fields.end()) {
            words_used.insert({value.egress, found_it->second.name});
          }
        }
      }
    }
    for (const auto &[op_id, time] : foreign_writes) {
      if (const std::optional<size_t> slot = slot_index(op_id)) {
        entry_of(slot_fields.at(op_id).size, *slot).fixed.emplace_back(time, time);
      }
    }
    // The slots a value may take, best first: the slot of an operand dying at it, then the free
    // slots that take every pair, fewest new pairs first, then a fresh one.
    //
    // `x = x op y` reads x before it writes it, in one statement: the value may take the slot of
    // an operand whose last read is this very op, when no other op of the same stage reads that
    // operand (a statement after this one in the stage would read the new value) and nothing
    // but ops reads it at all; a shift rotate's or always may take its shl half's. Among the free
    // slots, the one that adds the fewest new pairs: a round of a hash that lands on the slots
    // the round before it used repeats its pairs instead of spending fresh ones, as the ground
    // truth's fixed roles do, and later values find more slots still compatible.
    std::unordered_map<std::string, size_t> by_op; // By canonical op id, into this path's slotted values.
    for (size_t i = 0; i < values.size(); i++) {
      by_op.insert({values[i].def.op_id, i});
    }
    struct candidate_t {
      size_t index;
      bool fresh;
    };
    const auto candidates = [&](const value_t &value, const std::vector<pair_t> &pairs) -> std::vector<candidate_t> {
      std::vector<candidate_t> out;
      std::set<size_t> in_place;
      std::vector<std::string> dying;
      if (!value.def.in_place_of.empty()) {
        dying.push_back(value.def.in_place_of);
      }
      for (const auto &[source, rotation] : value.sources) {
        auto source_it = by_op.find(source);
        if (source_it == by_op.end()) {
          continue;
        }
        const value_t &operand = values[source_it->second];
        if (operand.to != value.from || operand.read_elsewhere || operand.def.width != value.def.width) {
          continue;
        }
        size_t readers_now = 0;
        auto readers_it    = slot_readers.find(source);
        if (readers_it != slot_readers.end()) {
          for (const auto &[reader, rot, eg] : readers_it->second) {
            auto reader_it = by_op.find(reader);
            readers_now += reader_it != by_op.end() && values[reader_it->second].from == value.from ? 1 : 0;
          }
        }
        if (readers_now <= 1) {
          dying.push_back(source);
        }
      }
      for (const std::string &op_id : dying) {
        auto slot_it = slot_fields.find(op_id);
        if (slot_it == slot_fields.end() || slot_it->second.size != value.def.width || !compatible(pairs, slot_it->second.name)) {
          continue;
        }
        const size_t index = *slot_index(op_id);
        if (in_place.contains(index)) {
          continue;
        }
        const slot_t &slot = entry_of(value.def.width, index);
        bool free          = slot.busy_until <= value.from;
        for (const auto &[from, to] : slot.fixed) {
          free &= to <= value.from || value.to < from;
        }
        if (free) {
          in_place.insert(index);
          out.push_back({index, false});
        }
      }
      std::vector<std::pair<size_t, size_t>> free_slots; // (new pairs, index)
      for (const slot_t &candidate : pools[value.def.width]) {
        if (in_place.contains(candidate.index)) {
          continue;
        }
        // Strictly after the last read: a write in the stage of a read of the same slot would
        // sit in one action with it, where P4 reads the written value.
        bool free = candidate.busy_until < value.from;
        for (const auto &[from, to] : candidate.fixed) {
          free &= to < value.from || value.to < from;
        }
        const code_t name = slot_name(value.def.width, candidate.index);
        if (!free || !compatible(pairs, name)) {
          continue;
        }
        size_t new_pairs = 0;
        for (const pair_t &pair : pairs) {
          new_pairs += slot_rotations.contains(pair_key(pair, name)) ? 0 : 1;
        }
        free_slots.emplace_back(new_pairs, candidate.index);
      }
      std::sort(free_slots.begin(), free_slots.end());
      for (const auto &[new_pairs, index] : free_slots) {
        out.push_back({index, false});
      }
      out.push_back({state_slots_used[value.def.width], true});
      return out;
    };

    // Taking a slot, and giving it back: everything a choice touches is logged, so a search can
    // undo it.
    struct undo_t {
      bits_t width;
      size_t index;
      bool fresh;
      int old_busy;
      std::string op_id;
      std::vector<std::tuple<bool, code_t, code_t>> new_rotations;
      std::vector<std::pair<bool, code_t>> new_words;
      bool extra    = false; // Another range of a unit on the slot its first value took: kept with the fixed ones.
      bool absent   = false; // A value of the unit on no value of this path: only its slot is recorded.
      bool inserted = true;  // Its op had no slot yet (a second instance of an op shares the first's).
    };
    const auto touched_words = [&](const value_t &value, const code_t &name) {
      std::vector<code_t> names{name};
      for (const auto &[op_id, rotation] : value.sources) {
        auto found_it = slot_fields.find(op_id);
        if (found_it != slot_fields.end()) {
          names.push_back(found_it->second.name);
        }
      }
      return names;
    };
    const auto take = [&](const value_t &value, const candidate_t &c, bool extra = false) -> undo_t {
      undo_t undo{value.def.width, c.index, c.fresh && !extra, 0, value.def.op_id, {}, {}};
      undo.extra = extra;
      if (undo.fresh) {
        state_slots_used[undo.width]++;
        pools[undo.width].push_back(slot_t{c.index, -1, {}});
      }
      slot_t &slot  = entry_of(undo.width, c.index);
      undo.old_busy = slot.busy_until;
      if (extra) {
        slot.fixed.emplace_back(value.from, value.to);
      } else {
        slot.busy_until = value.to;
      }
      const code_t name = slot_name(undo.width, c.index);
      undo.inserted     = slot_fields.insert({undo.op_id, var_t(name, value.def.out, undo.width, false, true, false)}).second;
      for (const pair_t &pair : pairs_of(value)) {
        auto [it, inserted] = slot_rotations.emplace(pair_key(pair, name), pair.rotation);
        if (inserted) {
          undo.new_rotations.push_back(it->first);
        }
      }
      for (const code_t &word : touched_words(value, name)) {
        if (words_used.insert({value.egress, word}).second) {
          undo.new_words.emplace_back(value.egress, word);
        }
      }
      return undo;
    };
    const auto give_back = [&](const undo_t &undo) {
      for (const auto &word : undo.new_words) {
        words_used.erase(word);
      }
      for (const auto &key : undo.new_rotations) {
        slot_rotations.erase(key);
      }
      if (undo.inserted) {
        slot_fields.erase(undo.op_id);
      }
      if (undo.absent) {
        return;
      }
      if (undo.extra) {
        entry_of(undo.width, undo.index).fixed.pop_back();
      } else {
        entry_of(undo.width, undo.index).busy_until = undo.old_busy;
      }
      if (undo.fresh) {
        pools[undo.width].pop_back();
        state_slots_used[undo.width]--;
      }
    };
    // The words a gress may touch, for the search below: it asks for few first. A group's normal
    // containers are the ceiling, not the target: the packet words the chain reads on the ALU sit
    // in the same group, its mocha containers first and the normal ones past that, and how
    // many there will be is only known once the statements are written (check_state_word_budget).
    size_t budget          = WORD_BUDGET;
    const auto over_budget = [&](const value_t &value, const candidate_t &c) {
      size_t count = 0;
      for (const auto &[egress, word] : words_used) {
        count += egress == value.egress ? 1 : 0;
      }
      for (const code_t &word : touched_words(value, slot_name(value.def.width, c.index))) {
        count += words_used.contains({value.egress, word}) ? 0 : 1;
      }
      return count > budget;
    };

    // A depth-first search over the path's values in their order, each taking its best slot
    // first, that backtracks when a gress would touch more words than one PHV group holds; the
    // greedy choice alone leaves words behind that the pairs then keep others out of (measured on
    // one plan: 14 egress words greedily, 11 by search). Past the node limit the
    // greedy choice stands.
    //
    // It takes slots for units, in the order of their first values: a value alone, or every value
    // of this path kept in one field (field_members) -- the instances of an op a loop's iterations
    // define in several passes among them -- which take one slot together.
    std::vector<std::vector<size_t>> units;
    {
      std::unordered_map<std::string, size_t> unit_of; // By field.
      for (size_t i = 0; i < values.size(); i++) {
        if (values[i].fixed) {
          continue;
        }
        const auto [unit_it, inserted] = unit_of.try_emplace(field_root(values[i].def.op_id), units.size());
        if (inserted) {
          units.emplace_back();
        }
        units[unit_it->second].push_back(i);
      }
    }
    for (const std::vector<size_t> &unit : units) {
      int live_until = -1;
      for (const size_t i : unit) {
        if (live_until > values[i].from) {
          std::cerr << "[homes] values kept in one field overlap: " << values[i].def.op_id << " from " << values[i].from << ", the field live until "
                    << live_until << "\n";
        }
        live_until = std::max(live_until, values[i].to);
      }
    }
    // The first value's candidates that the unit's other values fit too.
    const auto unit_candidates = [&](const std::vector<size_t> &unit) {
      const value_t &first = values[unit.front()];
      std::vector<candidate_t> out;
      for (const candidate_t &c : candidates(first, pairs_of(first))) {
        bool fits = true;
        for (size_t m = 1; fits && m < unit.size(); m++) {
          const value_t &value = values[unit[m]];
          fits                 = compatible(pairs_of(value), slot_name(value.def.width, c.index));
          if (fits && !c.fresh) {
            const slot_t &slot = entry_of(value.def.width, c.index);
            fits               = slot.busy_until < value.from;
            for (const auto &[from, to] : slot.fixed) {
              fits &= to < value.from || value.to < from;
            }
          }
        }
        if (fits) {
          out.push_back(c);
        }
      }
      return out;
    };
    const auto take_unit = [&](const std::vector<size_t> &unit, const candidate_t &c) {
      std::vector<undo_t> undos{take(values[unit.front()], c)};
      for (size_t m = 1; m < unit.size(); m++) {
        undos.push_back(take(values[unit[m]], c, /*extra=*/true));
      }
      // The field's values on other paths take the slot too, as fixed ones there.
      const value_t &first  = values[unit.front()];
      const auto members_it = field_members.find(field_root(first.def.op_id));
      if (members_it != field_members.end()) {
        for (const std::string &op_id : members_it->second) {
          if (slot_fields.contains(op_id)) {
            continue;
          }
          undo_t undo{first.def.width, c.index, false, 0, op_id, {}, {}};
          undo.absent = true;
          slot_fields.insert({op_id, var_t(slot_name(first.def.width, c.index), nullptr, first.def.width, false, true, false)});
          undos.push_back(undo);
        }
      }
      return undos;
    };
    const auto give_back_unit = [&](const std::vector<undo_t> &undos) {
      for (auto undo_it = undos.rbegin(); undo_it != undos.rend(); ++undo_it) {
        give_back(*undo_it);
      }
    };
    const auto unit_over_budget = [&](const std::vector<size_t> &unit, const candidate_t &c) {
      for (const size_t i : unit) {
        if (over_budget(values[i], c)) {
          return true;
        }
      }
      return false;
    };
    size_t nodes                       = 0;
    constexpr size_t NODE_LIMIT        = 200'000;
    std::function<bool(size_t)> search = [&](size_t k) -> bool {
      if (k == units.size()) {
        return true;
      }
      if (++nodes > NODE_LIMIT) {
        return false;
      }
      for (const candidate_t &c : unit_candidates(units[k])) {
        if (unit_over_budget(units[k], c)) {
          continue;
        }
        const std::vector<undo_t> undos = take_unit(units[k], c);
        if (search(k + 1)) {
          return true;
        }
        give_back_unit(undos);
        if (nodes > NODE_LIMIT) {
          return false;
        }
      }
      return false;
    };
    bool found = false;
    for (budget = MIN_WORD_BUDGET; budget <= WORD_BUDGET && !found; budget++) {
      nodes = 0;
      found = search(0);
    }
    budget -= found ? 1 : 0;
    if (!found) {
      budget = WORD_BUDGET;
      if (Walk::enabled()) {
        std::cerr << "[homes] no assignment within " << WORD_BUDGET << " words per gress after " << nodes << " nodes; taking the greedy one\n";
      }
      for (const std::vector<size_t> &unit : units) {
        const std::vector<candidate_t> fitting = unit_candidates(unit);
        if (fitting.empty()) {
          std::cerr << "[homes] no slot takes every value kept in the field of " << values[unit.front()].def.op_id << "\n";
        }
        take_unit(unit, fitting.empty() ? candidate_t{state_slots_used[values[unit.front()].def.width], true} : fitting.front());
      }
    } else if (Walk::enabled()) {
      std::cerr << "[homes] assignment within " << budget << " words per gress after " << nodes << " nodes\n";
    }
    for (const value_t &value : values) {
      if (!value.fixed) {
        std::vector<code_t> &planned = planned_sources[value.def.op_id];
        planned.clear();
        for (const auto &[op_id, rotation] : value.sources) {
          auto found_it = slot_fields.find(op_id);
          if (found_it != slot_fields.end()) {
            planned.push_back(found_it->second.name);
          }
        }
      }
    }
  };

  // A value several paths compute keeps the word of the first path planned, so that word has to be
  // free for as long as the value lives on ANY of them: a shared op can be read later on one path
  // than on another (its reader sharing an action that waits for something else there). The paths
  // are walked twice, first to measure how long each op's value lives at most, then to plan.
  std::unordered_map<std::string, int> longest_life; // By canonical op id and pass: last read - definition.
  for (const bool measuring : {true, false}) {
    if (!measuring) {
      slot_readers.clear();
    }
    for (const std::vector<const EPNode *> &path : paths) {
      std::vector<value_t> values;
      std::vector<std::pair<std::string, int>> foreign_writes;      // (op id, time): a shared action's other ops, at the call.
      std::unordered_map<std::string, size_t> value_index;          // By canonical op id, into `values`.
      std::unordered_map<std::string, std::string> symbol_producer; // A symbol -> the canonical op producing it, this path.
      int pass         = 0;
      bool egress_pass = false;
      // The pass an op runs in is the last pass of the gress its action is placed in, which is
      // the walk's pass but for the ops the EP orders after a cut and the placer kept on its near
      // side (a loop's step group past the last rotate before a crossing: placed in the ingress,
      // ordered after the SendToEgress). The emitter hoists them into the pass they are placed
      // in (plan_shared_runs), so their reads happen there: counted in the far pass, their
      // inputs looked read past the cut, and three words travelled for it.
      int last_ingress_pass = 0;
      int last_egress_pass  = -1;
      const auto pass_of    = [&](const std::string &op_id) -> int {
        const std::optional<Gress> placed = pipeline.get_placed_gress(tofino_ctx->find_compute_action(op_id));
        if (!placed) {
          return pass;
        }
        const bool placed_egress = *placed == Gress::Egress;
        if (placed_egress == egress_pass) {
          return pass;
        }
        const int last = placed_egress ? last_egress_pass : last_ingress_pass;
        return last >= 0 ? last : pass;
      };
      const auto time_of = [&](const std::string &op_id) { return pass_of(op_id) * STRIDE + stage_of(op_id); };
      // A def's sources on this path: the operands as they are, the symbols by what produced them here.
      const auto resolve_sources = [&](const def_t &def) {
        std::vector<std::pair<std::string, unsigned>> sources;
        for (const source_t &source : def.sources) {
          if (!source.op_id.empty()) {
            sources.emplace_back(source.op_id, source.rotation);
          }
          if (!source.symbol.empty()) {
            auto producer_it = symbol_producer.find(source.symbol);
            // Not a compute value on this path (a packet field, a register's value) if unknown.
            if (producer_it != symbol_producer.end() && producer_it->second != source.op_id) {
              sources.emplace_back(producer_it->second, source.rotation);
            }
          }
        }
        return sources;
      };
      // The ops whose words the def's statement reads: the resolved sources less the alias credits.
      const auto read_sources = [&](const def_t &def) {
        std::set<std::string> read;
        for (const source_t &source : def.sources) {
          if (!source.op_id.empty()) {
            read.insert(source.op_id);
          }
          if (!source.symbol.empty() && !source.symbol_is_alias) {
            auto producer_it = symbol_producer.find(source.symbol);
            if (producer_it != symbol_producer.end() && producer_it->second != source.op_id) {
              read.insert(producer_it->second);
            }
          }
        }
        return read;
      };

      for (size_t i = 0; i < path.size(); i++) {
        const Module *module = path[i]->get_module();
        if (!module) {
          continue;
        }
        // Only a hash chain's values live in slots; a compute op off every chain (the clock and
        // delta arithmetic feeding a hash) keeps its metadata variable, where nothing slices
        // it, and reaches the chain through the hash unit like any other outside value. What it
        // reads of the chain is read all the same: an exit xor holds its words to its own stage,
        // or the next rotate takes one of them first.
        const bool off_core =
            TofinoModuleFactory::is_compute_module(module) && !TofinoModuleFactory::is_hash_chain_node(ep->get_bdd(), module->get_node());
        // A module that leaves its node to be processed again (a cut: the node's own module comes
        // next, on the far side) reads nothing itself; counting the node's reads here, at a module
        // with no placed data structure, would hold the values to the end of the path.
        const Module *next  = i + 1 < path.size() ? path[i + 1]->get_module() : nullptr;
        const bool cut_here = next && next->get_node() == module->get_node();
        // Reads first: a value read here lives at least to this module's time.
        const std::unordered_set<std::string> reads = cut_here ? std::unordered_set<std::string>{} : reads_of(module);
        const bool is_compute                       = TofinoModuleFactory::is_compute_module(module);
        for (const std::string &symbol : reads) {
          auto producer_it = symbol_producer.find(symbol);
          if (producer_it == symbol_producer.end()) {
            continue;
          }
          value_t &value = values[value_index.at(producer_it->second)];
          int use        = INF;
          if (is_compute) {
            // The value lives to the op that reads it: the def whose sources name it, not the
            // module's earliest def (a materialized operand computed a stage earlier reads only its
            // own inputs). An op whose reads are not tracked, in the hash unit, reads at its own time.
            const std::vector<def_t> &reader_defs = defs_of(module);
            for (const def_t &def : reader_defs) {
              for (const auto &[source, rotation] : resolve_sources(def)) {
                if (source == producer_it->second) {
                  use = std::min(use, time_of(def.op_id));
                }
              }
              if (read_sources(def).contains(producer_it->second)) {
                value.read_to = std::max(value.read_to, time_of(def.op_id));
              }
            }
            if (use >= INF) {
              for (const def_t &def : reader_defs) {
                if (def.sources.empty()) {
                  use           = std::min(use, time_of(def.op_id));
                  value.read_to = std::max(value.read_to, time_of(def.op_id));
                }
              }
            }
          }
          // A compute module with no value of its own (its result is not a plain symbol) reads at
          // its action's stage, like any other module with a placed data structure.
          if (use >= INF) {
            if (const TofinoModule *reader = dynamic_cast<const TofinoModule *>(module)) {
              // A table or a register reads the value at its stage. A module that placed nothing (a
              // gateway, a hand-off to the controller) reads it at a stage the pipeline does not
              // know: the value lives to the end of the path.
              const std::unordered_set<DS_ID> dss = reader->get_generated_ds();
              int last                            = -1;
              for (const DS_ID &ds : dss) {
                last = std::max(last, pipeline.get_placed_stage(ds));
              }
              if (!dss.empty() && last >= 0) {
                use = pass * STRIDE + last;
              }
            }
          }
          if (use >= INF && Walk::enabled()) {
            std::cerr << "[homes] " << module->get_name() << " at node " << module->get_node()->get_id() << " holds " << symbol << " to the end\n";
          }
          if (!is_compute) {
            value.read_elsewhere = true;
            value.read_to        = std::max(value.read_to, use);
          }
          value.to = std::max(value.to, use);
        }
        if (off_core) {
          continue; // Its own values stay in metadata: no slot, no def here.
        }
        // A temporary is read by its own module's ops: it lives to the last of those that read it
        // (a shift rotate's operand to the halves, the halves to the or), or, for a hash op whose
        // reads are not tracked, to the module's last op.
        const std::vector<def_t> defs = defs_of(module);
        int module_time               = -1;
        std::unordered_map<std::string, int> read_within;
        for (const def_t &def : defs) {
          module_time = std::max(module_time, time_of(def.op_id));
          for (const auto &[source, rotation] : resolve_sources(def)) {
            read_within[source] = std::max(read_within.count(source) ? read_within.at(source) : -1, time_of(def.op_id));
          }
        }
        for (const def_t &def : defs) {
          const int time = time_of(def.op_id);
          auto index_it  = value_index.find(def.op_id);
          // Defined in an earlier pass: a loop's iteration running where an earlier one ran
          // (loop_key_t) defines the value again, in a range of its own on the same slot.
          if (index_it != value_index.end() && values[index_it->second].pass == pass) {
            // Defined already: a shared action holding several of this module's ops, or the op
            // node of an expression a rotate's operand computed first, which names that value.
            value_t &value = values[index_it->second];
            if (value.def.symbol.empty() && !def.symbol.empty()) {
              value.def.symbol            = def.symbol;
              value.def.out               = def.out;
              symbol_producer[def.symbol] = def.op_id;
            }
            for (const auto &source : resolve_sources(def)) {
              if (std::find(value.sources.begin(), value.sources.end(), source) == value.sources.end()) {
                value.sources.push_back(source);
                slot_readers[source.first].emplace_back(def.op_id, source.second, egress_pass);
              }
            }
            for (const std::string &read : read_sources(def)) {
              if (auto read_it = value_index.find(read); read_it != value_index.end()) {
                values[read_it->second].read_to = std::max(values[read_it->second].read_to, time);
              }
            }
            continue;
          }
          value_index[def.op_id] = values.size();
          values.push_back({def, time,
                            def.symbol.empty() ? std::max(time, read_within.count(def.op_id) ? read_within.at(def.op_id) : module_time) : time,
                            slot_fields.contains(def.op_id), egress_pass, resolve_sources(def)});
          values.back().pass   = pass_of(def.op_id);
          values.back().egress = values.back().pass != pass ? !egress_pass : egress_pass;
          for (const auto &[source, rotation] : values.back().sources) {
            slot_readers[source].emplace_back(def.op_id, rotation, egress_pass);
          }
          for (const std::string &read : read_sources(def)) {
            if (auto read_it = value_index.find(read); read_it != value_index.end() && read != def.op_id) {
              values[read_it->second].read_to = std::max(values[read_it->second].read_to, time);
            }
          }
          if (!def.symbol.empty()) {
            symbol_producer[def.symbol] = def.op_id;
          }
        }
        // The other ops of a shared action this module calls write their slots at the call.
        for (const def_t &def : defs) {
          if (const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(def.op_id)) {
            const ComputeAction *action = dynamic_cast<const ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(reuse->action));
            for (const compute_op_t &op : action->ops) {
              if (op.id != reuse->op.id) {
                foreign_writes.emplace_back(op.id, pass * STRIDE + pipeline.get_placed_stage(reuse->action));
              }
            }
          }
        }
        if (module->get_type() == ModuleType::Tofino_SendToEgress || module->get_type() == ModuleType::Tofino_Recirculate) {
          (egress_pass ? last_egress_pass : last_ingress_pass) = pass;
          pass++;
          egress_pass = module->get_type() == ModuleType::Tofino_SendToEgress;
        }
      }

      if (measuring) {
        for (const value_t &value : values) {
          int &life = longest_life[value.def.op_id + "#" + std::to_string(value.pass)];
          life      = std::max(life, value.to >= INF ? INF : value.to - value.from);
        }
        continue;
      }
      std::vector<value_t> slotted;
      for (value_t &value : values) {
        if (const int life = longest_life.at(value.def.op_id + "#" + std::to_string(value.pass)); value.to < INF) {
          value.to = life >= INF ? INF : std::max(value.to, value.from + life);
        }
        if (value.def.width % 8 == 0 && value.def.width <= 64) {
          slotted.push_back(value);
        }
      }
      allocate(slotted, foreign_writes);

      // A value whose word a statement reads past the pass defining it, or something other than
      // the chain reads (a hand-off carries the word to the controller), travels with the packet:
      // its slot is the state header's. Judged on the reads of the word itself on this path
      // (another path whose reads cross a cut marks the slot when it is planned), not on `to`:
      // that one also holds the slot for a symbol an operand computes over (source_of's both), a
      // sharing precaution, and is stretched by longest_life; both had a program carrying the
      // words the last step group consumed before the cut.
      for (const value_t &value : slotted) {
        const bool crosses = value.read_to >= INF || value.read_elsewhere || value.read_to >= (value.pass + 1) * STRIDE;
        if (crosses) {
          carried_slots.insert(slot_stem(slot_fields.at(value.def.op_id).name));
          if (getenv("SYNAPSE_CARRY_TRACE")) {
            const code_t stem = slot_stem(slot_fields.at(value.def.op_id).name);
            if (stem == "s32_7" || stem == "s32_9") {
              std::cerr << "[carry] " << stem << " <- " << value.def.op_id << " (" << value.def.symbol << ") pass " << value.pass << " read_to "
                        << value.read_to << (value.read_elsewhere ? " read_elsewhere" : "") << "\n";
            }
          }
        }
      }

      if (Walk::enabled()) {
        std::set<code_t> ingress_slots, egress_slots;
        for (const value_t &value : slotted) {
          (value.egress ? egress_slots : ingress_slots).insert(slot_fields.at(value.def.op_id).name);
        }
        std::cerr << "[homes] path of " << path.size() << " nodes: " << slotted.size() << " slotted values, " << (values.size() - slotted.size())
                  << " of other widths; slots: ingress " << ingress_slots.size() << ", egress " << egress_slots.size() << "\n";
        for (const value_t &value : slotted) {
          std::cerr << "  " << slot_fields.at(value.def.op_id).name << " <- " << value.def.op_id
                    << (value.def.symbol.empty() ? "" : " (" + value.def.symbol + ")") << " [" << value.from << ", "
                    << (value.to >= INF ? std::string("end") : std::to_string(value.to)) << "]" << (value.fixed ? " fixed" : "")
                    << (value.egress ? " egress" : "");
          for (const auto &[op_id, rotation] : value.sources) {
            auto found_it = slot_fields.find(op_id);
            std::cerr << " " << (found_it != slot_fields.end() ? found_it->second.name : op_id) << ":" << rotation;
          }
          std::cerr << "\n";
        }
      }
    }
  }
  if (Walk::enabled()) {
    size_t ingress_words = 0, egress_words = 0;
    for (const auto &[egress, name] : words_used) {
      (egress ? egress_words : ingress_words)++;
    }
    std::cerr << "[homes] words touched over every path: ingress " << ingress_words << ", egress " << egress_words << " (budget " << WORD_BUDGET
              << " each)\n";
  }

  // The slots nothing crosses a cut in move to the scratch header: same slots, same pairs, one
  // name apart. The emitter takes the names from slot_fields, so renaming here is all it takes.
  for (const auto &[width, slots] : state_slots_used) {
    for (size_t slot = 0; slot < slots; slot++) {
      const code_t stem = "s" + std::to_string(width) + "_" + std::to_string(slot);
      if (!carried_slots.contains(stem)) {
        scratch_slots.insert(stem);
      }
    }
  }
  for (auto &[op_id, var] : slot_fields) {
    if (scratch_slots.contains(slot_stem(var.name))) {
      var.name          = "hdr.sc." + slot_stem(var.name);
      var.original_name = var.name;
    }
  }
  if (Walk::enabled()) {
    std::cerr << "[homes] " << carried_slots.size() << " slots carried across cuts, " << scratch_slots.size() << " scratch\n";
  }
}

namespace {

// The template's cpu_h fields, ahead of those each program declares.
constexpr bits_t CPU_HEADER_FIXED_BITS = 72;

bits_t get_cpu_field_pad(bits_t offset, bits_t width) {
  bits_t alignment = 8;
  while (alignment < width && alignment < 32) {
    alignment *= 2;
  }
  return (alignment - offset % alignment) % alignment;
}

} // namespace

void TofinoSynthesizer::synthesize() {
  const BDD *bdd = target_ep->get_bdd();

  symbol_t device = bdd->get_device();
  symbol_t time   = bdd->get_time();

  alloc_var("meta.dev", device.expr, EXACT_NAME);
  alloc_var("meta.time", solver_toolbox.exprBuilder->Extract(time.expr, 0, 64), EXACT_NAME);

  fine_clock = bdd_reads_fine_clock(bdd);
  if (fine_clock) {
    code_template.get(MARKER_INGRESS_METADATA) << "  bit<16> time_low; // ingress_mac_tstamp[15:0], the clock below what `time` keeps\n";
    coder_t &apply_start = code_template.get(MARKER_INGRESS_APPLY_START);
    apply_start.indent();
    apply_start << "meta.time_low = ig_intr_md.ingress_mac_tstamp[15:0];\n";
  }

  // The NF reads the packet length as 16 bits (transpile_pkt_len).
  const symbol_t pkt_len = bdd->get_packet_len();
  if (!pkt_len.expr.isNull()) {
    alloc_var("meta.pkt_len", solver_toolbox.exprBuilder->Extract(pkt_len.expr, 0, 16), EXACT_NAME);
  }

  ingress_vars.push();

  survey_plan();

  // The chunks a ChecksumUpdate covers, for the extraction visitor's header layout: the headers
  // the call names by address are the nearest extractions of those addresses above it on its path.
  {
    std::vector<const EPNode *> pending{target_ep->get_root()};
    while (!pending.empty()) {
      const EPNode *ep_node = pending.back();
      pending.pop_back();
      pending.insert(pending.end(), ep_node->get_children().begin(), ep_node->get_children().end());

      const Module *module = ep_node->get_module();
      if (module && module->get_type() == ModuleType::Tofino_ModifyHeader) {
        // The bytes a rewrite writes from a computed value (rewritten_packet_bytes): a constant or
        // another packet field (a swap) ties nothing.
        const Tofino::ModifyHeader *rewrite = dynamic_cast<const Tofino::ModifyHeader *>(module);
        for (const expr_mod_t &change : rewrite->get_changes()) {
          bool computed = false;
          for (const std::string &name : symbol_t::get_symbols_names(change.expr)) {
            computed |= name != "packet_chunks";
          }
          if (computed) {
            rewritten_packet_bytes[chunk_key(rewrite->get_hdr())].emplace_back(change.offset / 8, (change.offset + change.width + 7) / 8);
          }
        }
      }
      if (!module || module->get_type() != ModuleType::Tofino_ChecksumUpdate) {
        continue;
      }
      const Tofino::ChecksumUpdate *update = dynamic_cast<const Tofino::ChecksumUpdate *>(module);

      const Tofino::ParserExtraction *ip = nullptr;
      const Tofino::ParserExtraction *l4 = nullptr;
      for (const EPNode *above = ep_node->get_prev(); above; above = above->get_prev()) {
        const Module *above_module = above->get_module();
        if (!above_module || above_module->get_type() != ModuleType::Tofino_ParserExtraction) {
          continue;
        }
        const Tofino::ParserExtraction *extraction = dynamic_cast<const Tofino::ParserExtraction *>(above_module);
        if (extraction->get_hdr_addr() == update->get_ip_hdr_addr() && !ip) {
          ip = extraction;
        } else if (extraction->get_hdr_addr() == update->get_l4_hdr_addr() && !l4) {
          l4 = extraction;
        }
      }
      assert_or_panic(ip && l4, "Checksum update without its headers extracted above it");

      // The deparser checksum covers whole headers: an IPv4 header without options and a TCP or
      // UDP header. A chunk holding only the two ports (an NF may borrow four bytes as its L4 header,
      // and carry a payload) gets the rest of the header parsed after it and its checksum
      // updated incrementally, from what the parser leaves of the original (emit_deparser_checksums).
      // Anything else is left as it was, the checksums untouched.
      const bool partial = l4->get_length() == 4;
      if (ip->get_length() != 20 || (l4->get_length() != 20 && l4->get_length() != 8 && !partial)) {
        std::cerr << "[checksum] BDD node " << module->get_node()->get_id() << ": L4 header of " << l4->get_length()
                  << " bytes, not recomputed in the deparser\n";
        continue;
      }

      const checksum_site_t site{chunk_key(ip->get_hdr()), chunk_key(l4->get_hdr()), partial};
      checksummed_chunks[site.ip_hdr]        = {true, ip->get_length()};
      checksummed_chunks[site.l4_hdr]        = {false, l4->get_length()};
      checksum_headers_of[ep_node->get_id()] = site;
    }
  }

  plan_value_homes(target_ep);
  plan_shared_runs(target_ep);
  plan_early_lookups(target_ep);
  EPVisitor::visit(target_ep);
  emit_action_variants(target_ep->get_ctx().get_target_ctx<TofinoContext>());

  // The runs every pass calls (plan_shared_runs), after the passes' whole if / else chain.
  {
    coder_t &after           = code_template.get(MARKER_INGRESS_APPLY_AFTER_PASSES);
    const Pipeline &pipeline = target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().pipeline;
    std::vector<size_t> runs;
    for (size_t r = 0; r < shared_runs.size(); r++) {
      if (shared_runs[r].after_passes) {
        runs.push_back(r);
      }
    }
    std::stable_sort(runs.begin(), runs.end(), [&](size_t a, size_t b) {
      return pipeline.get_placed_stage(shared_runs[a].actions.front()) < pipeline.get_placed_stage(shared_runs[b].actions.front());
    });
    for (const size_t r : runs) {
      after.indent();
      after << "if (" << shared_runs[r].flag << " == 1) {\n";
      after.inc();
      for (const code_t &call : shared_run_calls(shared_runs[r])) {
        after.indent();
        after << call << "\n";
      }
      after.dec();
      after.indent();
      after << "}\n";
    }
  }

  // The recirculation passes are mutually exclusive: the code path is read from the header the
  // previous pass wrote and is never reassigned, so they belong in one if / else-if chain.
  // Emitting them into a single coder nested each pass inside the previous one's block, which
  // left every pass after the first unreachable.
  {
    coder_t &recirc = code_template.get(MARKER_INGRESS_CONTROL_APPLY_RECIRC);
    for (code_path_t code_path = 0; code_path < recirc_coders.size(); code_path++) {
      recirc.indent();
      recirc << (code_path == 0 ? code_t("") : code_t("} else "));
      recirc << "if (hdr.recirc.code_path == ";
      recirc << (i64)code_path;
      recirc << ") {\n";
      recirc << recirc_coders[code_path].dump();
    }
    if (!recirc_coders.empty()) {
      recirc.indent();
      recirc << "}\n";
    }
  }

  // The template no longer hardcodes these: a solution that uses the egress pipeline must not
  // bypass it, and the egress parser needs a transition. Written here so a solution that does not
  // use egress emits exactly what the template used to contain.
  {
    coder_t &decision = code_template.get(MARKER_INGRESS_EGRESS_DECISION);
    decision.indent();
    if (uses_egress) {
      decision << "if (meta.to_egress == 1) {\n";
      decision.inc();
      decision.indent();
      decision << "ig_tm_md.bypass_egress = 0;\n";
      decision.dec();
      decision.indent();
      decision << "} else {\n";
      decision.inc();
      decision.indent();
      decision << "ig_tm_md.bypass_egress = 1;\n";
      decision.dec();
      decision.indent();
      decision << "}\n";
    } else {
      decision << "ig_tm_md.bypass_egress = 1;\n";
    }
  }

  transpile_pkt_len(target_ep);

  // Transpile the parser after the whole EP has been visited so we have all the headers available.

  ingress_vars.clear();
  ingress_vars.push();

  alloc_var("meta.dev", solver_toolbox.exprBuilder->Extract(device.expr, 0, 16), EXACT_NAME);
  alloc_var("meta.time", solver_toolbox.exprBuilder->Extract(time.expr, 0, 64), EXACT_NAME);

  ingress_vars.push();

  transpile_parser(get_tofino_parser(target_ep));

  coder_t &cpu_hdr           = get(MARKER_CPU_HEADER);
  bits_t cpu_offset          = CPU_HEADER_FIXED_BITS;
  const auto align_cpu_field = [&](bits_t width) {
    const bits_t pad = get_cpu_field_pad(cpu_offset, width);
    if (pad > 0) {
      cpu_hdr.indent();
      cpu_hdr << "@padding bit<" << pad << "> align_" << handoff_layout.cpu_field_padding.size() << ";\n";
    }
    handoff_layout.cpu_field_padding.push_back(pad);
    cpu_offset += pad + width;
  };

  if (handoff_layout.ships_time) {
    align_cpu_field(32);
    cpu_hdr.indent();
    cpu_hdr << "bit<32> time; // The ingress clock at the hand-off, the controller's now for the packet.\n";
  }
  if (handoff_layout.ships_time_low) {
    align_cpu_field(16);
    cpu_hdr.indent();
    cpu_hdr << "bit<16> time_low; // The 16 bits of the clock below those.\n";
  }
  for (const var_t &var : cpu_hdr_vars.get_all()) {
    const bits_t pad = var.is_bool() ? var.expr->getWidth() - 1 : (8 - var.expr->getWidth()) % 8;
    align_cpu_field(pad + (var.is_bool() ? 1 : var.expr->getWidth()));

    if (pad > 0) {
      cpu_hdr.indent();
      cpu_hdr << "@padding bit<";
      cpu_hdr << pad;
      cpu_hdr << "> pad_";
      cpu_hdr << var.get_stem();
      cpu_hdr << ";\n";
    }

    var.declare(cpu_hdr);
  }

  coder_t &recirc_hdr = get(MARKER_RECIRC_HEADER);
  std::unordered_set<code_t> declared_recirc_slots;
  for (const var_t &var : recirc_hdr_vars.get_all()) {
    if (!declared_recirc_slots.insert(var.get_stem()).second) {
      continue;
    }
    // A value that is a condition is carried as one bit; one that merely has the shape of one
    // (an index masked with `&`) is carried whole, and needs no more padding than its width does.
    const bool one_bit = var.is_bool() && (var.force_bool || var.expr->getWidth() == 1);
    bits_t pad         = one_bit ? 7 : (8 - var.expr->getWidth()) % 8;

    if (pad > 0) {
      recirc_hdr.indent();
      recirc_hdr << "@padding bit<";
      recirc_hdr << pad;
      recirc_hdr << "> pad_";
      recirc_hdr << var.get_stem();
      recirc_hdr << ";\n";
    }

    var.declare(recirc_hdr);
  }

  // Before the egress parser's start state is written: the egress checksum flag's init goes into
  // that state, ahead of its transition. The ingress deparser's block precedes its emit, which
  // synthesize() writes last.
  emit_deparser_checksums(false);
  emit_deparser_checksums(true);

  if (!uses_egress) {
    coder_t &eg_parser_start = code_template.get(MARKER_EGRESS_PARSER_START);
    eg_parser_start.indent();
    eg_parser_start << "transition accept;\n";
  }

  const bool has_state   = !carried_slots.empty();
  const bool has_scratch = !scratch_slots.empty();
  if (has_state || has_scratch) {
    coder_t &state_hdr = code_template.get(MARKER_EGRESS_STATE_HEADER);
    const auto declare = [&](const code_t &name, const std::set<code_t> &slots) {
      state_hdr << "header " << name << " {\n";
      for (const auto &[width, count] : state_slots_used) {
        for (size_t slot = 0; slot < count; slot++) {
          const code_t stem = "s" + std::to_string(width) + "_" + std::to_string(slot);
          if (slots.contains(stem)) {
            state_hdr << "  bit<" << width << "> " << stem << ";\n";
          }
        }
      }
      state_hdr << "}\n\n";
    };
    if (has_state) {
      state_hdr << "// The computed values' home: slots reused by live range. A real header -- valid from the start,\n";
      state_hdr << "// carried with the packet across every pass, dropped where it leaves -- so its fields are exact\n";
      state_hdr << "// containers: the allocator then keeps each one's slices in one container, instead of\n";
      state_hdr << "// spreading them and running out of PHV sources.\n";
      declare("state_h", carried_slots);
      for (const auto &[width, count] : state_slots_used) {
        for (size_t slot = 0; slot < count; slot++) {
          const code_t stem = "s" + std::to_string(width) + "_" + std::to_string(slot);
          if (carried_slots.contains(stem)) {
            handoff_layout.state_words.emplace_back(stem, width);
          }
        }
      }
    }
    if (has_scratch) {
      state_hdr << "// The chain's temporaries: header fields for the same reason, but nothing crosses a cut in\n";
      state_hdr << "// them, so the header is valid inside a pass only and invalidated before every deparser: it\n";
      state_hdr << "// never travels with the packet, whose bytes on the recirculation ports are the throughput.\n";
      declare("scratch_h", scratch_slots);
    }
  }

  // The crossings are mutually exclusive: the egress reads which one the packet took and runs
  // that block only, as the recirculation passes do.
  if (uses_egress) {
    coder_t &egress_apply = code_template.get(MARKER_EGRESS_CONTROL_APPLY);
    if (has_scratch) {
      // Ahead of whatever the walk wrote to the block: the temporaries are valid for the pass.
      const code_t written = egress_apply.dump();
      egress_apply.stream.str("");
      egress_apply.indent();
      egress_apply << "hdr.sc.setValid();\n" << written;
    }
    // Blocks calling one shared run are one arm (plan_shared_runs): what each does besides is
    // nested under its own code path, before and after the calls, as the marker splits it.
    std::unordered_map<code_path_t, size_t> run_of_block;
    for (size_t r = 0; r < shared_runs.size(); r++) {
      for (const EPNode *cut : shared_runs[r].egress_cuts) {
        if (auto it = egress_code_path_of.find(cut); it != egress_code_path_of.end()) {
          run_of_block[it->second] = r;
        }
      }
    }
    const code_t arm_indent = code_t((egress_apply.lvl + 1) * 2, ' ');
    const auto nest         = [&](code_path_t code_path, const code_t &body) {
      bool only_comments = true;
      std::stringstream scan(body);
      for (code_t line; only_comments && std::getline(scan, line);) {
        const size_t text = line.find_first_not_of(" \t");
        only_comments     = text == code_t::npos || line.compare(text, 2, "//") == 0;
      }
      if (only_comments) {
        return; // Nothing but the plan's notes: no block for them.
      }
      egress_apply << arm_indent << "if (hdr.egress_state.code_path == " << (i64)code_path << ") {\n";
      std::stringstream lines(body);
      code_t line;
      while (std::getline(lines, line)) {
        egress_apply << (line.empty() ? line : "  " + line) << "\n";
      }
      egress_apply << arm_indent << "}\n";
    };
    std::unordered_set<size_t> emitted_runs;
    bool first_arm = true;
    for (code_path_t code_path = 0; code_path < egress_coders.size(); code_path++) {
      const auto run_it = run_of_block.find(code_path);
      if (run_it == run_of_block.end()) {
        egress_apply.indent();
        egress_apply << (first_arm ? code_t("") : code_t("} else "));
        egress_apply << "if (hdr.egress_state.code_path == " << (i64)code_path << ") {\n";
        egress_apply << egress_coders[code_path].dump();
        first_arm = false;
        continue;
      }
      if (emitted_runs.contains(run_it->second)) {
        continue;
      }
      emitted_runs.insert(run_it->second);
      const shared_run_t &run = shared_runs[run_it->second];
      std::vector<code_path_t> arms;
      for (code_path_t other = 0; other < egress_coders.size(); other++) {
        if (auto it = run_of_block.find(other); it != run_of_block.end() && it->second == run_it->second) {
          arms.push_back(other);
        }
      }
      egress_apply.indent();
      egress_apply << (first_arm ? code_t("") : code_t("} else ")) << "if (";
      for (size_t i = 0; i < arms.size(); i++) {
        egress_apply << (i == 0 ? code_t("") : code_t(" || ")) << "hdr.egress_state.code_path == " << (i64)arms[i];
      }
      egress_apply << ") {\n";
      first_arm = false;
      if (run.callers.empty()) {
        const code_t marker = "// @shared-run " + std::to_string(run_it->second);
        std::vector<std::pair<code_t, code_t>> halves; // Each arm's block before and after the marker.
        for (const code_path_t arm : arms) {
          const code_t block = egress_coders[arm].dump();
          const size_t at    = block.find(marker);
          assert(at != code_t::npos && "A merged egress block without its shared run's marker");
          const size_t line_end = block.find('\n', at);
          halves.emplace_back(block.substr(0, block.rfind('\n', at) + 1), line_end == code_t::npos ? code_t("") : block.substr(line_end + 1));
        }
        for (size_t i = 0; i < arms.size(); i++) {
          nest(arms[i], halves[i].first);
        }
        for (const code_t &call : shared_run_calls(run)) {
          egress_apply << arm_indent << call << "\n";
        }
        for (size_t i = 0; i < arms.size(); i++) {
          nest(arms[i], halves[i].second);
        }
        continue;
      }
      // Blocks calling different parts of the run, merged by stage: a branch shares stages only
      // from where it starts (tofino/experiments/compute/README.md), so each block is cut at its top-level
      // compute calls, and its pieces and the run's calls go out in the order of the stages the
      // plan placed them at. A piece's stage is its last call's; what follows a block's last call
      // goes after every call of that stage.
      const code_t prefix             = "// @shared-run " + std::to_string(run_it->second) + " @ ";
      const TofinoContext *ladder_ctx = target_ep->get_ctx().get_target_ctx<TofinoContext>();
      const Pipeline &ladder_pipeline = ladder_ctx->get_tna().pipeline;
      static const std::regex call_line(R"(^\s*([A-Za-z_]\w*)\(\);\s*$)");
      const auto stage_of_action = [&](const code_t &name) -> int {
        int stage = ladder_pipeline.get_placed_stage(name);
        if (const size_t variant = name.rfind("_v"); stage < 0 && variant != code_t::npos) {
          stage = ladder_pipeline.get_placed_stage(name.substr(0, variant));
        }
        return stage;
      };
      struct piece_t {
        int stage;
        // 0: a block's piece up to a call; 1: a call of the run; 2: a piece or a call of a loop's step
        // (overwrites_loop_state); 3: a block's code after its last call.
        int rank;
        size_t order;
        std::optional<size_t> arm;
        code_t code;
        DS_ID call;
      };
      std::vector<piece_t> pieces;
      size_t order = 0;
      // The action a top-level call runs, the call itself or one of its companions (_h1, _k); none
      // for a variant (_v0), which runs a part of it.
      static const std::regex companion(R"(^(.+)_(?:h\d+|k)$)");
      const auto action_called = [&](const code_t &name) -> std::optional<DS_ID> {
        if (ladder_pipeline.get_placed_stage(name) >= 0) {
          return name;
        }
        if (std::smatch m; std::regex_match(name, m, companion) && ladder_pipeline.get_placed_stage(m[1].str()) >= 0) {
          return m[1].str();
        }
        return std::nullopt;
      };
      // Actions the blocks call at their top level, by the blocks calling them.
      std::map<DS_ID, std::set<code_path_t>> called_in_block;
      for (size_t i = 0; i < arms.size(); i++) {
        std::stringstream lines(egress_coders[arms[i]].dump());
        int depth = 0;
        for (code_t line; std::getline(lines, line);) {
          if (std::smatch m; depth == 0 && std::regex_match(line, m, call_line)) {
            if (const std::optional<DS_ID> action = action_called(m[1].str())) {
              called_in_block[*action].insert(arms[i]);
            }
          }
          for (const char c : line) {
            depth += c == '{' ? 1 : (c == '}' ? -1 : 0);
          }
        }
      }
      // A block's call of an action the run calls, or that another block calls too (an op reusing
      // it from another path of the pass): one call covers them all, guarded by their code paths,
      // as a branch shares stages only from where it starts.
      std::set<DS_ID> merged_calls(run.actions.begin(), run.actions.end());
      for (const auto &[action, blocks] : called_in_block) {
        if (blocks.size() > 1) {
          merged_calls.insert(action);
        }
      }
      for (size_t i = 0; i < arms.size(); i++) {
        std::stringstream lines(egress_coders[arms[i]].dump());
        code_t pending;
        int depth        = 0;
        int stage        = 0;
        const auto flush = [&](int rank) {
          if (!pending.empty()) {
            pieces.push_back({stage, rank, order++, i, pending, ""});
            pending.clear();
          }
        };
        for (code_t line; std::getline(lines, line);) {
          if (const size_t at = line.find(prefix); at != code_t::npos && depth == 0) {
            stage = std::max(stage, stage_of_action(line.substr(at + prefix.size())));
            flush(0);
            continue;
          }
          if (std::smatch m; depth == 0 && std::regex_match(line, m, call_line)) {
            if (const std::optional<DS_ID> action = action_called(m[1].str()); action && merged_calls.contains(*action)) {
              stage = std::max(stage, stage_of_action(*action));
              flush(0);
              continue;
            }
          }
          pending += line + "\n";
          for (const char c : line) {
            depth += c == '{' ? 1 : (c == '}' ? -1 : 0);
          }
          std::smatch m;
          if (depth == 0 && std::regex_match(line, m, call_line)) {
            if (const int call_stage = stage_of_action(m[1].str()); call_stage >= 0) {
              // A variant (_v0) runs a part of its action: the step, if the action holds one.
              const code_t called  = m[1].str();
              const size_t variant = called.rfind("_v");
              const DS_ID action   = action_called(called).value_or(variant != code_t::npos ? called.substr(0, variant) : called);
              stage                = std::max(stage, call_stage);
              flush(overwrites_loop_state(action) ? 2 : 0);
            }
          }
        }
        flush(3);
      }
      for (const DS_ID &action : merged_calls) {
        pieces.push_back({stage_of_action(action), overwrites_loop_state(action) ? 2 : 1, order++, std::nullopt, "", action});
      }
      std::stable_sort(pieces.begin(), pieces.end(),
                       [](const piece_t &a, const piece_t &b) { return std::tie(a.stage, a.rank, a.order) < std::tie(b.stage, b.rank, b.order); });
      // Each action once, under the code paths of the blocks calling it when not every block does.
      for (size_t p = 0; p < pieces.size(); p++) {
        if (pieces[p].arm) {
          code_t code = pieces[p].code;
          while (p + 1 < pieces.size() && pieces[p + 1].arm == pieces[p].arm) {
            code += pieces[++p].code;
          }
          nest(arms[*pieces[p].arm], code);
          continue;
        }
        const DS_ID &action = pieces[p].call;
        if (compute_action_folded(action)) {
          continue;
        }
        std::set<code_path_t> calling_paths;
        if (const auto callers_it = run.callers.find(action); callers_it != run.callers.end()) {
          for (const EPNode *cut : callers_it->second) {
            calling_paths.insert(egress_code_path_of.at(cut));
          }
        }
        if (const auto block_it = called_in_block.find(action); block_it != called_in_block.end()) {
          calling_paths.insert(block_it->second.begin(), block_it->second.end());
        }
        const std::vector<code_path_t> calling(calling_paths.begin(), calling_paths.end());
        const bool guarded = !calling.empty() && calling.size() < arms.size();
        if (guarded) {
          egress_apply << arm_indent << "if (";
          for (size_t i = 0; i < calling.size(); i++) {
            egress_apply << (i == 0 ? code_t("") : code_t(" || ")) << "hdr.egress_state.code_path == " << (i64)calling[i];
          }
          egress_apply << ") {\n";
        }
        for (const code_t &call : compute_action_calls(ladder_ctx, action)) {
          egress_apply << arm_indent << (guarded ? "  " : "") << call << "\n";
        }
        if (guarded) {
          egress_apply << arm_indent << "}\n";
        }
      }
    }
    if (!egress_coders.empty()) {
      egress_apply.indent();
      egress_apply << "}\n";
    }
    if (has_scratch) {
      egress_apply.indent();
      egress_apply << "hdr.sc.setInvalid();\n"; // Never deparsed: the last statement of the block.
    }
  }

  if (uses_egress) {
    coder_t &eg_state_hdr = code_template.get(MARKER_EGRESS_STATE_HEADER);
    eg_state_hdr << "header egress_state_h {\n";
    eg_state_hdr << "  bit<16> code_path;\n";
    eg_state_hdr << "  bit<32> time; // The ingress clock, ingress_mac_tstamp[47:16]: the packet's time in the egress too.\n";
    if (fine_clock) {
      eg_state_hdr << "  bit<16> time_low; // ingress_mac_tstamp[15:0]\n";
    }
    std::unordered_set<code_t> declared_egress_slots;
    for (const var_t &var : egress_state_hdr_vars.get_all()) {
      if (!declared_egress_slots.insert(var.get_stem()).second) {
        continue;
      }
      const bits_t pad = var.is_bool() ? 7 : (8 - var.expr->getWidth()) % 8;
      if (pad > 0) {
        eg_state_hdr << "  @padding bit<" << pad << "> pad_" << var.get_stem() << ";\n";
      }
      eg_state_hdr << "  ";
      var.declare(eg_state_hdr);
    }
    eg_state_hdr << "}\n";

    // Helpers the ingress control has inline. Emitted only when the egress is used, so a solution
    // that stays in ingress comes out byte-identical. They go in their own marker ahead of the
    // control's body: this runs after the plan has been walked, and P4 wants a declaration before
    // its use, so appending to the body's coder would put them after the actions that call them.
    coder_t &eg_control = code_template.get(MARKER_EGRESS_CONTROL_HELPERS);
    eg_control << "  action swap(inout bit<8> a, inout bit<8> b) {\n";
    eg_control << "    bit<8> tmp = a;\n";
    eg_control << "    a = b;\n";
    eg_control << "    b = tmp;\n";
    eg_control << "  }\n\n";
    for (const bits_t width : {16, 24, 32}) {
      eg_control << "  action swap" << width << "(inout bit<" << width << "> a, inout bit<" << width << "> b) {\n";
      eg_control << "    bit<" << width << "> tmp = a;\n";
      eg_control << "    a = b;\n";
      eg_control << "    b = tmp;\n";
      eg_control << "  }\n\n";
    }

    code_template.get(MARKER_INGRESS_EGRESS_STATE_FIELD) << "  egress_state_h egress_state;\n";
    code_template.get(MARKER_EGRESS_EGRESS_STATE_FIELD) << "  egress_state_h egress_state;\n";
    code_template.get(MARKER_INGRESS_METADATA) << "  bit<1> to_egress;\n";
    // Metadata is not zeroed on Tofino: without this a packet that never sets it can inherit a 1
    // from an earlier one and run through an egress chain meant for another path.
    coder_t &to_egress_init = code_template.get(MARKER_INGRESS_APPLY_START);
    to_egress_init.indent();
    to_egress_init << "meta.to_egress = 0;\n";

    coder_t &eg_parser = code_template.get(MARKER_EGRESS_PARSER_START);
    // hdr.recirc precedes egress_state in the header struct, and visit(SendToEgress) sets it valid
    // so that every crossing carries it. Without extracting it here the egress parser reads
    // egress_state out of the recirculation header's bytes, hdr.recirc stays invalid in egress,
    // and the egress's writes to it are dead: bf-p4c then eliminates the whole egress compute
    // chain, which is how a plan that discards half its work looked like it fit.
    eg_parser.indent();
    eg_parser << "pkt.extract(hdr.recirc);\n";
    eg_parser.indent();
    eg_parser << "pkt.extract(hdr.egress_state);\n";
    if (has_state) {
      eg_parser.indent();
      eg_parser << "pkt.extract(hdr.st);\n"; // Travels after egress_state, in struct order.
    }
    coder_t &eg_hdrs = code_template.get(MARKER_EGRESS_HEADERS);
    for (const code_t &hdr_name : egress_parser_hdrs) {
      eg_parser.indent();
      eg_parser << "pkt.extract(" << hdr_name << ");\n";
      const code_t stem = hdr_name.substr(hdr_name.rfind('.') + 1);
      eg_hdrs << "  " << stem << "_h " << stem << ";\n";
    }
    eg_parser.indent();
    eg_parser << "transition accept;\n";

    // The state header has to live as long as the packet is going round. The ingress writes it
    // before the crossing and reads it again on the pass after the lap, so dropping it in the
    // egress -- or never extracting it on the way back in -- makes those reads return zero. It is
    // dropped where the packet actually leaves, alongside the recirculation header.
    coder_t &parse_recirc = code_template.get(MARKER_PARSE_RECIRC);
    parse_recirc.indent();
    parse_recirc << "pkt.extract(hdr.egress_state);\n";
  }

  if (has_scratch) {
    code_template.get(MARKER_INGRESS_EGRESS_STATE_FIELD) << "  scratch_h sc;\n";
    code_template.get(MARKER_EGRESS_EGRESS_STATE_FIELD) << "  scratch_h sc;\n";
    coder_t &apply_start = code_template.get(MARKER_INGRESS_APPLY_START);
    apply_start.indent();
    apply_start << "hdr.sc.setValid();\n";
    // Its last statement: whatever leaves the ingress -- to a port, the egress, the recirculation
    // port or the controller -- is deparsed without the temporaries.
    coder_t &apply_end = code_template.get(MARKER_INGRESS_EGRESS_DECISION);
    apply_end.indent();
    apply_end << "hdr.sc.setInvalid();\n";
  }
  if (has_state) {
    code_template.get(MARKER_INGRESS_EGRESS_STATE_FIELD) << "  state_h st;\n";
    code_template.get(MARKER_EGRESS_EGRESS_STATE_FIELD) << "  state_h st;\n";
    coder_t &apply_start = code_template.get(MARKER_INGRESS_APPLY_START);
    apply_start.indent();
    apply_start << "hdr.st.setValid();\n";
    coder_t &parse_recirc = code_template.get(MARKER_PARSE_RECIRC);
    parse_recirc.indent();
    parse_recirc << "pkt.extract(hdr.st);\n";
    // To the controller the state header goes along, after the cpu header, and comes back with
    // it (handoff_layout); fwd_to_cpu keeps it.
    coder_t &parse_cpu = code_template.get(MARKER_PARSE_CPU);
    parse_cpu.indent();
    parse_cpu << "pkt.extract(hdr.st);\n";
  }

  coder_t &ingress_deparser = get(MARKER_INGRESS_DEPARSER_APPLY);
  ingress_deparser.indent();
  ingress_deparser << "pkt.emit(hdr);";

  if (!uses_egress) {
    const auto drop_in = [&](const char *marker, const code_t &header) {
      coder_t &action = code_template.get(marker);
      action.indent();
      action << header << ".setInvalid();\n";
    };
    drop_in(MARKER_INGRESS_FWD, "hdr.cpu");
    drop_in(MARKER_INGRESS_FWD_TO_CPU, "hdr.recirc");
    drop_in(MARKER_INGRESS_FWD_NF_DEV, "hdr.recirc");
    if (has_state) {
      drop_in(MARKER_INGRESS_FWD_NF_DEV, "hdr.st");
    }
  } else {
    // With an egress, the headers carrying data-plane state are dropped after the forwarding table
    // rather than inside its actions, because an action cannot ask whether the egress is still
    // ahead. A packet still bound for the egress keeps them -- the egress parser extracts them
    // unconditionally -- and the egress drops them itself where the packet leaves from there.
    coder_t &leave       = code_template.get(MARKER_INGRESS_LEAVE);
    const code_t not_yet = uses_egress ? " && meta.to_egress == 0" : "";
    leave.indent();
    leave << "if (meta.leaving != 0" << not_yet << ") {\n";
    leave.inc();
    leave.indent();
    leave << "hdr.recirc.setInvalid();\n";
    if (uses_egress) {
      leave.indent();
      leave << "hdr.egress_state.setInvalid();\n";
    }
    leave.dec();
    leave.indent();
    leave << "}\n";
    // The dual: a packet that stays drops the cpu header. One the controller declined comes back
    // carrying it, and recirculating with it still valid puts it ahead of the recirculation
    // header, which is the only one parse_recirc reads -- every byte after it lands wrong.
    leave.indent();
    leave << "if (meta.leaving == 0) {\n";
    leave.inc();
    leave.indent();
    leave << "hdr.cpu.setInvalid();\n";
    leave.dec();
    leave.indent();
    leave << "}\n";
    if (has_state) {
      leave.indent();
      leave << "if (meta.leaving == 1" << not_yet << ") {\n";
      leave.inc();
      leave.indent();
      leave << "hdr.st.setInvalid();\n";
      leave.dec();
      leave.indent();
      leave << "}\n";
    }
  }

  if (Walk::enabled()) {
    target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().pipeline.dump_placements(std::cerr);
  }

  emit_decision_tree_tables();
  declare_digests_of_controller_filled_caches();

  std::vector<std::regex> folded_calls;
  for (const DS_ID &action : calls_before_declaration) {
    if (compute_action_folded(action)) {
      folded_calls.emplace_back("^\\s*" + action + "(?:_h\\d+|_k|_v\\d+)?\\(\\);\\s*$");
    }
  }

  const tna_properties_t &properties = target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().tna_config.properties;
  const size_t containers_per_group =
      properties.phv_normal_containers_per_group + properties.phv_mocha_containers_per_group + properties.phv_dark_containers_per_group;
  const code_t complete_program = move_lookups_ahead_of_independent_statements(apply_each_table_once(
      split_registers_into_parts(one_table_per_register(group_assignments_ahead_of_register_executes(copy_clock_into_cpu_header_once(
          copy_fields_read_in_pieces_through_hash(write_tree_values_into_recirculation_header(merge_identical_recirculation_code_paths(
              refine_carried_words(expand_early_lookups(expand_shared_runs_before(code_template.dump()))))))))))));
  const bool group_nearly_full  = find_linked_words(complete_program).has_nearly_full_group(containers_per_group);
  const code_t final_program    = group_nearly_full
                                      ? fit_linked_fields_in_one_group(share_fields_of_exclusive_paths(keep_linked_fields_whole(complete_program)))
                                      : complete_program;
  check_state_word_budget(final_program);

  std::ofstream ofs(out_file);
  std::stringstream program(final_program);
  for (code_t line; std::getline(program, line);) {
    if (std::none_of(folded_calls.begin(), folded_calls.end(), [&](const std::regex &call) { return std::regex_match(line, call); })) {
      ofs << line << "\n";
    }
  }
  ofs.close();
}

void TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const Module *module = ep_node->get_module();
  if (module->get_target() == TargetType::Tofino) {
    ingress_apply.indent();
    ingress_apply << "// EP node  " << ep_node->get_id() << ":" << module->get_name() << "\n";
    ingress_apply.indent();
    ingress_apply << "// BDD node " << module->get_node()->dump(true, true) << "\n";
  }

  EPVisitor::visit(ep, ep_node);
}

// The packet length the NF reads (pkt_len). The ingress has no frame length -- only the egress
// intrinsic metadata carries one -- but it has the IPv4 total length, which is the frame's less the
// link header and any padding: what the NF counts, for every frame that is not padded.
void TofinoSynthesizer::transpile_pkt_len(const EP *ep) {
  const symbol_t pkt_len = ep->get_bdd()->get_packet_len();
  if (pkt_len.expr.isNull()) {
    return;
  }

  bool used = false;
  std::vector<const EPNode *> pending{ep->get_root()};
  while (!pending.empty() && !used) {
    const EPNode *ep_node = pending.back();
    pending.pop_back();
    const Module *module = ep_node->get_module();
    if (module && module->get_target() == TargetType::Tofino && module->get_node() && module->get_node()->get_used_symbols().has(pkt_len.name)) {
      used = true;
    }
    for (const EPNode *child : ep_node->get_children()) {
      pending.push_back(child);
    }
  }
  if (!used) {
    return;
  }

  // The IPv4 chunk: the one the parser extracts when the ethertype (the 16 bits before it) selects
  // 0x0800, and how many bytes of link header come before it.
  struct ip_chunk_t {
    klee::ref<klee::Expr> hdr;
    bytes_t offset;
  };
  std::optional<ip_chunk_t> ip;
  std::function<void(const ParserState *, bytes_t)> walk = [&](const ParserState *state, bytes_t offset) {
    if (!state || ip.has_value()) {
      return;
    }
    switch (state->type) {
    case ParserStateType::Extract: {
      const ParserStateExtract *extract = dynamic_cast<const ParserStateExtract *>(state);
      walk(extract->next, offset + extract->hdr->getWidth() / 8);
    } break;
    case ParserStateType::DnsResponse: {
      walk(dynamic_cast<const ParserStateDnsResponse *>(state)->next, offset);
    } break;
    case ParserStateType::Select: {
      const ParserStateSelect *select = dynamic_cast<const ParserStateSelect *>(state);
      for (const parser_selection_t &selection : select->selections) {
        for (klee::ref<klee::Expr> value : selection.values) {
          if (selection.target->getWidth() != 16 || !is_constant(value)) {
            continue;
          }
          const u64 v = solver_toolbox.value_from_expr(value);
          if (v != 0x0800 && v != 0x0008) {
            continue;
          }
          const ParserState *taken = selection.negated ? select->on_false : select->on_true;
          if (taken && taken->type == ParserStateType::Extract) {
            ip = ip_chunk_t{dynamic_cast<const ParserStateExtract *>(taken)->hdr, offset};
            return;
          }
        }
      }
      walk(select->on_true, offset);
      walk(select->on_false, offset);
    } break;
    case ParserStateType::Terminate:
      break;
    }
  };
  walk(get_tofino_parser(ep).get_initial_state(), 0);
  assert_or_panic(ip.has_value(), "pkt_len is read but no IPv4 header is parsed");

  // The total length is the chunk's bytes 2 and 3, as a slice of the field they came out in.
  const std::vector<hdr_field_t> &fields = hdr_fields_by_hdr.at(chunk_key(ip->hdr));
  const std::optional<var_t> ip_var      = hdr_vars.get(ip->hdr);
  assert(ip_var && "IPv4 header not found");
  code_t total_len;
  for (const hdr_field_t &field : fields) {
    if (field.offset <= 2 && 4 <= field.offset + field.width / 8) {
      const bits_t hi = field.width - 1 - 8 * (2 - field.offset);
      total_len       = field.name + "[" + std::to_string(hi) + ":" + std::to_string(hi - 15) + "]";
    }
  }
  assert_or_panic(!total_len.empty(), "The IPv4 total length is split across fields");

  const var_t var(code_t("meta.pkt_len"), solver_toolbox.exprBuilder->Extract(pkt_len.expr, 0, 16), 16, false, false, false);
  declare_var_in_ingress_metadata(var);

  coder_t &init = code_template.get(MARKER_INGRESS_APPLY_START);
  init.indent();
  init << "meta.pkt_len = 0;\n";
  init.indent();
  init << "if (" << ip_var->name << ".isValid()) {\n";
  init.inc();
  init.indent();
  init << "meta.pkt_len = " << total_len << " + " << ip->offset << ";\n";
  init.dec();
  init.indent();
  init << "}\n";
}

// The branch a parser condition takes is recorded for the ingress: a flag per condition, cleared
// when parsing starts and set in the state the true branch leads to. Emitting both branches'
// tables back to back with nothing telling them apart ran both on every packet (a DNS
// response also went through the session lookup and the counters), and made bf-p4c order the
// tables of one branch after the other's.
void TofinoSynthesizer::transpile_parser(const Parser &parser) {
  coder_t &ingress_parser = get(MARKER_INGRESS_PARSER);

  // The parser holds every parse operation of the BDD, but the plan may run some of them on the
  // controller, which parses the raw packet itself. The switch stops at those: their conditions name header fields it never
  // allocated, and the bytes stay in the payload.
  const auto on_switch = [this](const ParserState *state) {
    if (state->type != ParserStateType::Extract && state->type != ParserStateType::Select) {
      return true;
    }
    return std::any_of(state->ids.begin(), state->ids.end(), [this](bdd_node_id_t id) { return parser_vars.count(id) > 0; });
  };

  std::unordered_map<const ParserState *, std::vector<code_t>> state_flags;
  {
    std::vector<code_t> cleared;
    std::vector<const ParserState *> pending{parser.get_initial_state()};
    std::unordered_set<const ParserState *> seen;
    while (!pending.empty()) {
      const ParserState *state = pending.back();
      pending.pop_back();
      if (!state || seen.count(state)) {
        continue;
      }
      seen.insert(state);
      if (!on_switch(state)) {
        continue;
      }
      switch (state->type) {
      case ParserStateType::Extract:
        pending.push_back(dynamic_cast<const ParserStateExtract *>(state)->next);
        break;
      case ParserStateType::DnsResponse:
        pending.push_back(dynamic_cast<const ParserStateDnsResponse *>(state)->next);
        break;
      case ParserStateType::Select: {
        const ParserStateSelect *select = dynamic_cast<const ParserStateSelect *>(state);
        const ParserState *on_true      = select->selections.empty() ? (select->constant_branch ? select->on_true : nullptr) : select->on_true;
        for (bdd_node_id_t id : state->ids) {
          const code_t flag = parser_condition_flag(id);
          const var_t var(flag, nullptr, 1, false, false, false);
          declare_var_in_ingress_metadata(var);
          // The parser writes whole containers: a flag set in one state would clear another
          // flag packed with it and set in an earlier state (a UDP path lost its
          // length check's flag to the port check's). One container per flag.
          declare_pragma("pa_solitary", var);
          cleared.push_back(flag + " = 0;");
          if (on_true) {
            state_flags[on_true].push_back(flag + " = 1;");
          }
        }
        pending.push_back(select->on_true);
        pending.push_back(select->on_false);
      } break;
      case ParserStateType::Terminate:
        break;
      }
    }
    std::vector<code_t> &initial = state_flags[parser.get_initial_state()];
    initial.insert(initial.begin(), cleared.begin(), cleared.end());
  }
  auto emit_flags = [&ingress_parser, &state_flags](const ParserState *state) {
    for (const code_t &line : state_flags[state]) {
      ingress_parser.indent();
      ingress_parser << line << "\n";
    }
  };

  std::vector<const ParserState *> states{parser.get_initial_state()};
  bool state_init = true;

  while (!states.empty()) {
    const ParserState *state = states.front();
    states.erase(states.begin());

    ingress_vars.push();

    for (bdd_node_id_t id : state->ids) {
      if (parser_vars.find(id) != parser_vars.end()) {
        const Stack &vars = parser_vars.at(id);
        ingress_vars.insert_back(vars);
      }
    }

    if (!on_switch(state)) {
      const code_t state_name = get_parser_state_name(state, state_init);
      ingress_parser.indent();
      ingress_parser << "state " << state_name << " {\n";
      ingress_parser.inc();
      emit_flags(state);
      ingress_parser.indent();
      ingress_parser << "transition accept;\n";
      ingress_parser.dec();
      ingress_parser.indent();
      ingress_parser << "}\n";
      ingress_vars.pop();
      state_init = false;
      continue;
    }

    switch (state->type) {
    case ParserStateType::Extract: {
      const ParserStateExtract *extract = dynamic_cast<const ParserStateExtract *>(state);
      const code_t state_name           = get_parser_state_name(state, state_init);

      std::optional<var_t> hdr_var = hdr_vars.get(extract->hdr);
      assert(hdr_var && "Header not found");

      assert(extract->next && "Next state not found");
      const code_t next_state = get_parser_state_name(extract->next, false);

      ingress_parser.indent();
      ingress_parser << "state " << state_name << " {\n";

      ingress_parser.inc();
      emit_flags(state);
      ingress_parser.indent();
      ingress_parser << "pkt.extract(" << hdr_var->name << ");\n";

      // A field the incremental L4 checksum update subtracts has to be subtracted in the state
      // that extracts it (bf-p4c): the addresses in the IPv4 chunk's state, the ports in theirs.
      const std::optional<checksum_site_t> partial = partial_checksum_site_of(chunk_key(extract->hdr));
      if (const std::optional<checksum_site_t> ip_of = partial_checksum_site_of_ip(chunk_key(extract->hdr))) {
        for (const code_t &proto : {code_t("udp"), code_t("tcp")}) {
          ingress_parser.indent();
          ingress_parser << proto << "_checksum.subtract({" << hdr_field_list(hdr_fields_by_hdr.at(ip_of->ip_hdr), 12, 20) << "});\n";
        }
      }
      if (!partial) {
        ingress_parser.indent();
        ingress_parser << "transition " << next_state << ";\n";
      } else {
        // The rest of the L4 header, by the protocol the IPv4 header carries, and the residual:
        // the original checksum less the fields a rewrite may change (the addresses, the ports)
        // and the checksum itself, over everything else including the payload the parser never
        // sees. The deparser adds the fields back as rewritten (emit_deparser_checksums).
        const std::vector<hdr_field_t> &ip = hdr_fields_by_hdr.at(partial->ip_hdr);
        const std::vector<hdr_field_t> &l4 = hdr_fields_by_hdr.at(partial->l4_hdr);
        for (const code_t &proto : {code_t("udp"), code_t("tcp")}) {
          ingress_parser.indent();
          ingress_parser << proto << "_checksum.subtract({" << hdr_field_list(l4, 0, 4) << "});\n";
        }
        ingress_parser.indent();
        ingress_parser << "transition select (" << hdr_field_slice(ip, 9) << ") {\n";
        ingress_parser.inc();
        ingress_parser.indent();
        ingress_parser << "8w0x06: " << state_name << "_tcp_rest;\n";
        ingress_parser.indent();
        ingress_parser << "8w0x11: " << state_name << "_udp_rest;\n";
        ingress_parser.indent();
        ingress_parser << "default: " << next_state << ";\n";
        ingress_parser.dec();
        ingress_parser.indent();
        ingress_parser << "}\n";
        ingress_parser.dec();
        ingress_parser.indent();
        ingress_parser << "}\n";
        for (const code_t &proto : {code_t("udp"), code_t("tcp")}) {
          const code_t rest = hdr_var->name + "_" + proto + "_rest";
          ingress_parser.indent();
          ingress_parser << "state " << state_name << "_" << proto << "_rest {\n";
          ingress_parser.inc();
          ingress_parser.indent();
          ingress_parser << "pkt.extract(" << rest << ");\n";
          ingress_parser.indent();
          ingress_parser << proto << "_checksum.subtract({" << rest << ".csum});\n";
          ingress_parser.indent();
          ingress_parser << proto << "_checksum.subtract_all_and_deposit(meta." << proto << "_residual);\n";
          ingress_parser.indent();
          ingress_parser << "transition " << next_state << ";\n";
          ingress_parser.dec();
          ingress_parser.indent();
          ingress_parser << "}\n";
        }
      }

      if (!partial) {
        ingress_parser.dec();
        ingress_parser.indent();
        ingress_parser << "}\n";
      }

      states.push_back(extract->next);
    } break;
    case ParserStateType::Select: {
      const ParserStateSelect *select = dynamic_cast<const ParserStateSelect *>(state);
      const code_t state_name         = get_parser_state_name(state, state_init);

      auto get_selection_state_name = [state_name](size_t i) -> code_t { return state_name + "_" + std::to_string(i); };

      // Nothing to select on (the condition only checked the packet length): the branch every
      // frame takes.
      if (select->selections.empty()) {
        const ParserState *taken = select->constant_branch ? select->on_true : select->on_false;
        assert(taken && "Next state not found");
        ingress_parser.indent();
        ingress_parser << "state " << state_name << " {\n";
        ingress_parser.inc();
        emit_flags(state);
        ingress_parser.indent();
        ingress_parser << "transition " << get_parser_state_name(taken, false) << ";\n";
        ingress_parser.dec();
        ingress_parser.indent();
        ingress_parser << "}\n";
        states.push_back(taken);
        break;
      }

      ingress_parser.indent();
      ingress_parser << "state " << state_name << " {\n";

      ingress_parser.inc();
      emit_flags(state);
      ingress_parser.indent();
      ingress_parser << "transition " << get_selection_state_name(0) << ";\n";

      ingress_parser.dec();
      ingress_parser.indent();
      ingress_parser << "}\n";

      for (size_t i = 0; i < select->selections.size(); i++) {
        const parser_selection_t &selection = select->selections[i];
        const code_t selection_state_name   = state_name + "_" + std::to_string(i);

        ingress_parser.indent();
        ingress_parser << "state " << get_selection_state_name(i) << " {\n";

        ingress_parser.inc();
        ingress_parser.indent();
        ingress_parser << "transition select (" << transpiler.transpile(selection.target) << ") {\n";

        ingress_parser.inc();

        const code_t next_true = get_parser_state_name(select->on_true, false);
        const code_t next_false =
            i < select->selections.size() - 1 ? get_selection_state_name(i + 1) : get_parser_state_name(select->on_false, false);

        // parser_selection_t carries `negated` and this emitter used to ignore it, so a condition
        // like BDD node 5's `!(17 == protocol)` came out as `17: on_true`. Measured consequence on
        // Seen: IPv4 protocol 0x11 (UDP) reached the 160-bit TCP header and 0x06 (TCP) fell
        // through to the 64-bit UDP one, so a TCP packet never got a TCP header at all.
        //
        // Un-negated, the chain is an OR: selection i matches -> on_true, else try the next.
        // Negated it is the De Morgan dual, an AND of nots: a match settles it as false, and only
        // falling off the end of the chain reaches on_true.
        const code_t on_match   = selection.negated ? get_parser_state_name(select->on_false, false) : next_true;
        const code_t on_default = !selection.negated ? next_false
                                                     : (i < select->selections.size() - 1 ? get_selection_state_name(i + 1)
                                                                                          : get_parser_state_name(select->on_true, false));

        // Labels take the selector's declared width, which can exceed the NF value's (the
        // 16-bit device selects on the 32-bit meta.dev).
        const std::optional<var_t> selector = ingress_vars.get(selection.target);
        const bits_t selector_width = selector ? (selector->name == "meta.dev" ? 32 : selector->size) : 0; // meta.dev: the template's bit<32>.
        // A packet field is read little-endian by the NF and is big-endian in the parser, so a
        // constant it is compared to is swapped -- unless the NF already read it big-endian.
        const std::optional<LibCore::consecutive_bytes_t> target_bytes = LibCore::get_consecutive_bytes(selection.target);
        const transpiler_opt_t label_opt =
            target_bytes && target_bytes->network_order ? TRANSPILER_OPT_NO_OPTION : TRANSPILER_OPT_SWAP_CONST_ENDIANNESS;
        for (klee::ref<klee::Expr> value : selection.values) {
          klee::ref<klee::Expr> label = value;
          if (selector_width > value->getWidth() && is_constant(value)) {
            label = solver_toolbox.exprBuilder->ZExt(value, selector_width);
          }
          ingress_parser.indent();
          ingress_parser << transpiler.transpile(label, label_opt) << ": " << on_match << ";\n";
        }

        ingress_parser.indent();
        ingress_parser << "default: " << on_default << ";\n";

        ingress_parser.dec();
        ingress_parser.indent();
        ingress_parser << "}\n";

        ingress_parser.dec();
        ingress_parser.indent();
        ingress_parser << "}\n";
      }

      states.push_back(select->on_true);
      states.push_back(select->on_false);
    } break;
    case ParserStateType::DnsResponse: {
      const ParserStateDnsResponse *dns_response = dynamic_cast<const ParserStateDnsResponse *>(state);
      transpile_dns_response_parser(dns_response, state_init, state_flags[state]);
      states.push_back(dns_response->next);
    } break;
    case ParserStateType::Terminate: {
      const ParserStateTerminate *terminate = dynamic_cast<const ParserStateTerminate *>(state);
      const code_t state_name               = get_parser_state_name(state, state_init);

      ingress_parser.indent();
      ingress_parser << "state " << state_name << " {\n";

      ingress_parser.inc();
      emit_flags(state);
      ingress_parser.indent();
      ingress_parser << "transition ";
      if (terminate->accept) {
        ingress_parser << "accept";
      } else {
        ingress_parser << "reject";
      }
      ingress_parser << ";\n";

      ingress_parser.dec();
      ingress_parser.indent();
      ingress_parser << "}\n";
    } break;
    }

    ingress_vars.pop();

    state_init = false;
  }
}

TofinoSynthesizer::var_t TofinoSynthesizer::alloc_var(const code_t &proposed_name, klee::ref<klee::Expr> expr, alloc_opt_t option) {
  assert(!expr.isNull());

  code_t name = (option & EXACT_NAME) ? proposed_name : create_unique_name(proposed_name);

  if (option & IS_INGRESS_METADATA) {
    // Past an egress crossing the metadata lives in the egress struct, which the Egress control
    // takes as eg_md; there is no `meta` on that side of the pipeline.
    name = (in_egress ? "eg_md." : "meta.") + name;
  }

  var_t var(name, expr, expr->getWidth(), option & FORCE_BOOL, option & (HEADER | HEADER_FIELD), option & BUFFER);
  var.holds_bytes = option & HOLDS_BYTES;

  if (!(option & SKIP_STACK_ALLOC)) {
    if (option & HEADER) {
      hdr_vars.push(var);
    } else {
      ingress_vars.insert_back(var);
    }
  }

  return var;
}

TofinoSynthesizer::var_t TofinoSynthesizer::alloc_var(const code_t &proposed_name, bits_t size, alloc_opt_t option) {
  code_t name = (option & EXACT_NAME) ? proposed_name : create_unique_name(proposed_name);

  if (option & IS_INGRESS_METADATA) {
    // Past an egress crossing the metadata lives in the egress struct, which the Egress control
    // takes as eg_md; there is no `meta` on that side of the pipeline.
    name = (in_egress ? "eg_md." : "meta.") + name;
  }

  const var_t var(name, nullptr, size, option & FORCE_BOOL, option & (HEADER | HEADER_FIELD), option & BUFFER);

  if (!(option & SKIP_STACK_ALLOC)) {
    if (option & HEADER) {
      hdr_vars.push(var);
    } else {
      ingress_vars.insert_back(var);
    }
  }

  return var;
}

code_path_t TofinoSynthesizer::alloc_recirc_coder() {
  const size_t size = recirc_coders.size();
  recirc_coders.emplace_back(code_template.get(MARKER_INGRESS_CONTROL_APPLY_RECIRC).lvl + 1);
  return size;
}

code_path_t TofinoSynthesizer::alloc_egress_coder() {
  const size_t size = egress_coders.size();
  egress_coders.emplace_back(code_template.get(MARKER_EGRESS_CONTROL_APPLY).lvl + 1);
  return size;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToController *node) {
  flag_pending_checksum();

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);
  const Symbols &symbols = node->get_symbols();

  // Under a cached structure's punt gate, the packet only goes up if the gate let it.
  std::optional<code_t> punt_gate;
  for (const EPNode *above = ep_node->get_prev(); above && !punt_gate; above = above->get_prev()) {
    if (auto found = punt_gate_vars.find(above->get_id()); found != punt_gate_vars.end()) {
      punt_gate = found->second;
    }
  }
  if (punt_gate) {
    ingress_apply.indent();
    ingress_apply << "if (" << *punt_gate << ") {\n";
    ingress_apply.inc();
  }

  ingress_apply.indent();
  ingress_apply << "fwd_op = fwd_op_t.FORWARD_TO_CPU;\n";
  ingress_apply.indent();
  ingress_apply << "build_cpu_hdr(" << ep->get_cpu_code_path(ep_node) << ");\n";

  // The packet's time for the controller (handoff_layout).
  ingress_apply.indent();
  ingress_apply << "hdr.cpu.time = meta.time;\n";
  handoff_layout.ships_time = true;
  if (fine_clock) {
    ingress_apply.indent();
    ingress_apply << "hdr.cpu.time_low = meta.time_low;\n";
    handoff_layout.ships_time_low = true;
  }

  for (const symbol_t &symbol : symbols.get()) {
    std::optional<var_t> var = ingress_vars.get(symbol.expr);

    if (!var) {
      // A paired register cell comes back from its register action as its two halves, each a
      // variable of its own: the cell is shipped as them side by side, the high half first, each
      // as the controller reads a number (packet bytes held in wire order swapped).
      const bits_t width = symbol.expr->getWidth();
      const std::optional<var_t> low =
          width % 2 == 0 ? ingress_vars.get(solver_toolbox.exprBuilder->Extract(symbol.expr, 0, width / 2)) : std::nullopt;
      const std::optional<var_t> high =
          width % 2 == 0 ? ingress_vars.get(solver_toolbox.exprBuilder->Extract(symbol.expr, width / 2, width / 2)) : std::nullopt;
      if (low && high && low->size == width / 2 && high->size == width / 2 && !low->is_header_field && !high->is_header_field) {
        const var_t cell("hdr.cpu." + symbol.name, symbol.expr, width, false, false, false);
        handoff_layout.cpu_symbol_field[ep_node->get_id()][symbol.name] = symbol.name;
        cpu_hdr_vars.push(cell);
        const auto as_number = [](const var_t &half) { return half.holds_bytes ? Transpiler::swap_endianness(half.name, half.size) : half.name; };
        ingress_apply.indent();
        ingress_apply << cell.name << " = " << as_number(*high) << " ++ " << as_number(*low) << ";\n";
        continue;
      }
      dbg_vars();
      panic("Variable %s not found in stack", expr_to_string(symbol.expr, true).c_str());
    }

    if (var->is_header_field) {
      // A packet header field the controller reads from the packet itself. A state word travels
      // with the state header, whole: the controller reads it there (handoff_layout).
      if (var->name.rfind("hdr.st.", 0) == 0) {
        handoff_layout.symbol_word[ep_node->get_id()][symbol.name] = slot_stem(var->name);
      }
      assert_or_panic(var->name.rfind("hdr.sc.", 0) != 0, "A value the controller reads lives in a scratch word: %s", var->name.c_str());
      continue;
    }

    var_t cpu_var = *var;
    cpu_var.name  = "hdr.cpu." + var->get_stem();

    // The controller lays this header out from the BDD symbol's width, so the data plane has to
    // declare the same width. A 64-bit symbol whose data plane value is 32 bits made the P4 header
    // 48 bytes against the controller's 56, and every field past it was read at the wrong offset.
    const bits_t symbol_width = symbol.expr->getWidth();
    const bool widened        = symbol_width > cpu_var.size;

    if (widened) {
      cpu_var.size = cpu_var.original_size = symbol_width;
    }

    handoff_layout.cpu_symbol_field[ep_node->get_id()][symbol.name] = cpu_var.get_stem();
    cpu_hdr_vars.push(cpu_var);

    // Only the word's last bit is written below; the rest is @padding (handoff_layout).
    if (cpu_var.is_bool()) {
      handoff_layout.bool_symbols.insert(symbol.name);
    }

    // A sliced write cannot go through the hash unit, so it stays a plain copy.
    const bool sliced = symbol.name == "next_time";
    // Every computed value, not just the ones a rotate cut directly. The controller header is
    // written on the slow path, all of its fields at once, and they all end up in the compute
    // chain's supercluster, so an unwrapped one drags the whole group back into the ALU. The
    // egress-state and recirculation writes below are different: those are few and on the fast
    // path, and wrapping the uncut ones there only spends hash-distribution units.
    // A widened write carries the cast, and 64 bits do not fit the hash unit's 32-bit immediate.
    const bool via_hash = !sliced && !widened && is_state_word(var->name);

    ingress_apply.indent();
    if (via_hash) {
      ingress_apply << "@in_hash { ";
    }
    ingress_apply << cpu_var.name;
    if (sliced) {
      ingress_apply << "[47:16]";
    }
    ingress_apply << " = ";
    if (widened) {
      ingress_apply << "(" << Transpiler::type_from_size(symbol_width) << ")";
    }
    // The controller reads the header as numbers: packet bytes held in wire order go byte-swapped.
    ingress_apply << (var->holds_bytes ? Transpiler::swap_endianness(var->name, var->size) : var->name);
    ingress_apply << ";";
    ingress_apply << (via_hash ? " }\n" : "\n");
  }

  if (punt_gate) {
    ingress_apply.dec();
    ingress_apply.indent();
    ingress_apply << "} else {\n";
    ingress_apply.inc();
    if (node->get_gated_dst_device().isNull()) {
      ingress_apply.indent();
      ingress_apply << "fwd_op = fwd_op_t.DROP;\n";
    } else {
      transpile_forward(ingress_apply, node->get_gated_dst_device());
    }
    ingress_apply.dec();
    ingress_apply.indent();
    ingress_apply << "}\n";
  }

  return EPVisitor::Action::doChildren;
}

namespace {

// The packet bytes (indices into packet_chunks) `expr` reads, or nothing when it reads anything else.
std::optional<std::unordered_set<u64>> packet_bytes_read(klee::ref<klee::Expr> expr) {
  std::unordered_set<u64> bytes;
  bool only_packet                                      = true;
  const std::function<void(klee::ref<klee::Expr>)> walk = [&](klee::ref<klee::Expr> e) {
    if (e->getKind() == klee::Expr::Read) {
      const klee::ReadExpr *read      = llvm::dyn_cast<klee::ReadExpr>(e.get());
      const klee::ConstantExpr *index = llvm::dyn_cast<klee::ConstantExpr>(read->index.get());
      if (read->updates.root->name != "packet_chunks" || !index) {
        only_packet = false;
        return;
      }
      bytes.insert(index->getZExtValue());
      return;
    }
    for (unsigned i = 0; i < e->getNumKids(); i++) {
      walk(e->getKid(i));
    }
  };
  walk(expr);
  if (!only_packet || bytes.empty()) {
    return {};
  }
  return bytes;
}

// The packet bytes the plan rewrites on its way to `ep_node`.
std::unordered_set<u64> packet_bytes_rewritten(const EPNode *ep_node) {
  std::unordered_set<u64> rewritten;
  const auto add = [&rewritten](klee::ref<klee::Expr> original) {
    const std::function<void(klee::ref<klee::Expr>)> walk = [&](klee::ref<klee::Expr> e) {
      if (e->getKind() == klee::Expr::Read) {
        if (const klee::ConstantExpr *index = llvm::dyn_cast<klee::ConstantExpr>(llvm::dyn_cast<klee::ReadExpr>(e.get())->index.get())) {
          rewritten.insert(index->getZExtValue());
        }
        return;
      }
      for (unsigned i = 0; i < e->getNumKids(); i++) {
        walk(e->getKid(i));
      }
    };
    walk(original);
  };
  for (const EPNode *n = ep_node; n; n = n->get_prev()) {
    const Tofino::ModifyHeader *modify = dynamic_cast<const Tofino::ModifyHeader *>(n->get_module());
    if (!modify) {
      continue;
    }
    klee::ref<klee::Expr> hdr = modify->get_hdr();
    for (const LibCore::expr_mod_t &mod : modify->get_changes()) {
      add(klee::ExtractExpr::create(hdr, mod.offset, mod.width));
    }
    for (const LibCore::expr_byte_swap_t &swap : modify->get_swaps()) {
      add(klee::ExtractExpr::create(hdr, swap.byte0 * 8, 8));
      add(klee::ExtractExpr::create(hdr, swap.byte1 * 8, 8));
    }
  }
  return rewritten;
}

} // namespace

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Recirculate *node) {
  assert(ep_node->get_children().size() == 1);
  const EPNode *next = ep_node->get_children()[0];

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  // Reached past a crossing, the port and the header's ingress-only fields (ingress_port, dev)
  // still have to be written in the ingress; only the values this pass computed are written here.
  coder_t &pass_end = (in_egress && ingress_coder_at_cut) ? *ingress_coder_at_cut : ingress_apply;

  // 1. Allocate a new recirculation code path
  const code_path_t code_path = alloc_recirc_coder();

  // 2. Build the recirculation header and populate it with the current stack
  pass_end.indent();
  pass_end << "fwd_op = fwd_op_t.RECIRCULATE;\n";
  pass_end.indent();
  pass_end << "build_recirc_hdr(" << code_path << ");\n";
  if (dns_response_declared) {
    pass_end.indent();
    pass_end << "hdr.dns_cname.rd_length_lo = 0;\n";
  }

  Stacks stack_backup = ingress_vars;

  // The first stack contains the variables set up right at the beginning of the ingress processing.
  // Every other stack contains variables introduced by modules.
  Stack first_stack              = ingress_vars.get_first_stack();
  std::vector<var_t> recirc_vars = first_stack.get_all();
  // A recirculation from the egress comes back through the ingress, where the clock is meta.time
  // again, not the egress name a crossing gave it.
  for (var_t &var : recirc_vars) {
    if (var.name == EGRESS_TIME || var.original_name == EGRESS_TIME) {
      var.name          = "meta.time";
      var.original_name = "meta.time";
    }
  }

  // A variable can be known under several expressions (an alias: the same value another
  // module computes, e.g. a register's returned value); each of them must resolve to the
  // recirculation header field after the recirculation, so aliases are kept, not squashed.
  std::unordered_map<code_t, var_t> local_recirc_vars_by_name;

  // Slot counters restart for every recirculation, so the fields this pass needs land on the same
  // header slots another pass uses for its own values.
  begin_recirc_slots();

  // Only what the rest of the processing needs goes around: a chain of computations leaves
  // many dead temporaries behind, and a header holding them all doesn't fit the PHV. Live:
  // every symbol a BDD node reachable from here uses (from the final BDD, not the module's
  // symbols, which the search computed before later reorderings), plus everything a later
  // hand-off to the controller ships for its replay of the data-plane decisions.
  const std::unordered_set<std::string> live_symbols = live_symbols_past(ep, node->get_node(), next);
  const auto is_live                                 = [&live_symbols](const var_t &var) {
    if (var.expr.isNull() || var.transient) {
      return false;
    }
    for (const std::string &name : symbol_t::get_symbols_names(var.expr)) {
      if (live_symbols.contains(name)) {
        return true;
      }
    }
    return false;
  };

  // A value made of packet bytes a header field holds and the plan has not rewritten is in the
  // packet the next pass parses: it reads the field, and nothing goes around for it.
  const std::unordered_set<u64> rewritten = packet_bytes_rewritten(ep_node);
  const auto in_reparsed_packet           = [&](const var_t &var) {
    const std::optional<std::unordered_set<u64>> bytes = packet_bytes_read(var.expr);
    return bytes && std::none_of(bytes->begin(), bytes->end(), [&rewritten](u64 byte) { return rewritten.contains(byte); }) &&
           ingress_vars.get_hdr(var.expr).has_value();
  };

  for (const Stack &stack : ingress_vars.get_all()) {
    for (const var_t &var : stack.get_all()) {
      if (first_stack.get_exact(var.expr)) {
        continue;
      }

      if (var.is_header_field) {
        recirc_vars.push_back(var);
        continue;
      }

      if (!is_live(var) || in_reparsed_packet(var)) {
        continue;
      }

      var_t recirc_var = var;
      recirc_var.name  = recirc_var.flatten_name();

      auto found_it = local_recirc_vars_by_name.find(recirc_var.name);
      if (found_it != local_recirc_vars_by_name.end()) {
        var_t alias = found_it->second;
        alias.expr  = var.expr;
        alias.size  = var.size;
        recirc_vars.push_back(alias);
        continue;
      }

      const code_t slot_kind = recirc_var.is_bool() ? code_t("b") : std::to_string(recirc_var.expr->getWidth());
      const size_t slot      = recirc_slot_for(recirc_var.name, slot_kind);

      var_t local_recirc_var         = recirc_var;
      local_recirc_var.name          = "hdr.recirc.f" + slot_kind + "_" + std::to_string(slot);
      local_recirc_var.original_name = local_recirc_var.name;

      var_t slot_var = recirc_var;
      slot_var.name  = "f" + slot_kind + "_" + std::to_string(slot);
      recirc_hdr_vars.push(slot_var);
      recirc_vars.push_back(local_recirc_var);
      local_recirc_vars_by_name.insert({recirc_var.name, local_recirc_var});

      const bool via_hash = is_state_word(var.name); // A state word: the copy must not slice it on the ALU.
      ingress_apply.indent();
      if (via_hash) {
        ingress_apply << "@in_hash { ";
      }
      ingress_apply << local_recirc_var.name;
      ingress_apply << " = ";
      ingress_apply << var.name;
      ingress_apply << ";";
      ingress_apply << (via_hash ? " }\n" : "\n");
    }
  }

  // 3. Replace the ingress apply coder with the recirc coder (restored below: a recirculation
  // can sit inside another's code path, whose remaining branches must keep going there).
  const std::optional<code_path_t> enclosing_recirc_code_path = active_recirc_code_path;
  active_recirc_code_path                                     = code_path;

  // 4. Clear the stack, rebuild it with hdr.recirc fields, and setup the recirculation code block
  ingress_vars.clear();
  ingress_vars.push();
  for (const var_t &var : recirc_vars) {
    ingress_vars.insert_back(var, /*allow_duplicates=*/true);
  }

  // A recirculated packet re-enters through the ingress pipeline, so everything past this point
  // belongs there even when the recirculation itself was reached from the egress. Leaving the flag
  // set emits the whole tail of the program inside the egress control, where the ingress-only
  // helpers (fwd_op, build_cpu_hdr) are not in scope.
  const bool enclosing_in_egress     = in_egress;
  coder_t *const enclosing_cut_coder = ingress_coder_at_cut;
  in_egress                          = false;
  ingress_coder_at_cut               = nullptr;

  ingress_vars.push();
  visit(ep, next);
  ingress_vars.pop();

  // 5. Revert the state back to before the recirculation was made
  in_egress               = enclosing_in_egress;
  ingress_coder_at_cut    = enclosing_cut_coder;
  active_recirc_code_path = enclosing_recirc_code_path;
  ingress_vars            = stack_backup;

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToEgress *node) {
  assert(ep_node->get_children().size() == 1);
  const EPNode *next = ep_node->get_children()[0];

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  uses_egress = true;

  // The egress parser has to see exactly what the ingress deparser emitted. Only packets that
  // crossed here reach it, and they all took this one path, so the headers extracted along the
  // way are the whole story.
  {
    std::vector<code_t> hdrs;
    for (const EPNode *prev = ep_node; prev; prev = prev->get_prev()) {
      const Module *prev_module = prev->get_module();
      if (!prev_module || prev_module->get_type() != ModuleType::Tofino_ParserExtraction) {
        continue;
      }
      const Tofino::ParserExtraction *extraction = dynamic_cast<const Tofino::ParserExtraction *>(prev_module);
      if (const std::optional<var_t> hdr_var = hdr_vars.get(extraction->get_hdr())) {
        hdrs.push_back(hdr_var->name);
      }
    }
    std::reverse(hdrs.begin(), hdrs.end());
    egress_parser_hdrs = hdrs;
  }

  const code_path_t egress_code_path = alloc_egress_coder();
  egress_code_path_of[ep_node]       = egress_code_path;
  ingress_apply.indent();
  ingress_apply << "meta.to_egress = 1;\n";
  // The egress parser extracts the recirculation header ahead of the state one, so the crossing
  // has to carry it whether or not this pass came from a recirculation -- otherwise the egress
  // reads the state header out of the packet's own bytes. Where the packet did come from one,
  // this keeps what that pass put there: the egress never reads these fields, and it drops the
  // header before the packet leaves, so they cost nothing on the wire.
  ingress_apply.indent();
  ingress_apply << "hdr.recirc.setValid();\n";
  ingress_apply.indent();
  ingress_apply << "hdr.egress_state.setValid();\n";
  ingress_apply.indent();
  ingress_apply << "hdr.egress_state.code_path = " << (i64)egress_code_path << ";\n";
  ingress_apply.indent();
  ingress_apply << "hdr.egress_state.time = meta.time;\n";
  if (fine_clock) {
    ingress_apply.indent();
    ingress_apply << "hdr.egress_state.time_low = meta.time_low;\n";
  }

  Stacks stack_backup = ingress_vars;

  // Unlike a recirculation, the values the ingress starts with (meta.time, meta.dev, the ingress
  // port) are *not* in scope on the far side of a crossing: the egress control takes eg_md, and
  // those fields belong to the ingress. So they travel like anything else the egress still needs,
  // rather than being assumed available -- referring to them by their ingress names emitted
  // `meta.time` inside control Egress, which does not compile.
  Stack first_stack = ingress_vars.get_first_stack();
  std::vector<var_t> egress_vars;
  std::unordered_map<code_t, var_t> local_egress_vars_by_name;
  // Slot counters restart for every crossing (see egress_slot_for).
  begin_egress_slots();

  // Same liveness rule as a recirculation: only what a BDD node reachable from here still uses
  // travels, or the header does not fit the PHV.
  // A hand-off to the controller past the cut ships the data-plane state it replays, so those
  // symbols have to cross too (live_symbols_past counts them).
  const std::unordered_set<std::string> live_symbols = live_symbols_past(ep, node->get_node(), next);
  const auto is_live                                 = [&live_symbols](const var_t &var) {
    if (var.expr.isNull() || var.transient) {
      return false;
    }
    for (const std::string &name : symbol_t::get_symbols_names(var.expr)) {
      if (live_symbols.contains(name)) {
        return true;
      }
    }
    return false;
  };

  // The names an earlier crossing gave slots to and that cross here too keep theirs, so they
  // are reserved before the new names take the free ones.
  for (const Stack &stack : ingress_vars.get_all()) {
    for (const var_t &var : stack.get_all()) {
      if (!var.is_header_field && var.original_name != "meta.time" && is_live(var)) {
        reserve_egress_slot(var_t(var).flatten_name());
      }
    }
  }

  for (const Stack &stack : ingress_vars.get_all()) {
    for (const var_t &var : stack.get_all()) {
      if (var.is_header_field) {
        egress_vars.push_back(var);
        continue;
      }

      // The clock travels in the egress-state header, as the 32 bits [47:16] the ingress keeps
      // (so the shift convention holds on the far side), for two reasons: the egress reading its
      // own timestamp gave the same packet two clocks, and reading it into metadata was a table
      // at stage 0 that the first action of the ladder arm reading the clock waited on, which
      // moved the gateway of every later arm, and so the whole chain after it, a stage down.
      if (var.original_name == "meta.time") {
        var_t egress_time         = var;
        egress_time.name          = EGRESS_TIME;
        egress_time.original_name = egress_time.name;
        egress_vars.push_back(egress_time);
        continue;
      }

      if (!is_live(var)) {
        continue;
      }

      // Already in the crossing header from an earlier crossing of this chain (a recirculation
      // in between re-extracts it): it stays where it is, in its slot.
      if (var.name.rfind("hdr.egress_state.", 0) == 0) {
        egress_vars.push_back(var);
        continue;
      }

      var_t egress_var = var;
      egress_var.name  = egress_var.flatten_name();

      auto found_it = local_egress_vars_by_name.find(egress_var.name);
      if (found_it != local_egress_vars_by_name.end()) {
        var_t alias = found_it->second;
        alias.expr  = var.expr;
        alias.size  = var.size;
        egress_vars.push_back(alias);
        continue;
      }

      // Whole 32-bit words only, the device included (a 16-bit field next to the chain's sliced
      // words landed in byte containers the parser's port-metadata state overwrote on every pass,
      // measured: the tagged ACK's device came out zero).
      const code_t slot_kind = egress_var.is_bool() ? code_t("b") : std::to_string(egress_var.expr->getWidth());
      const size_t slot      = egress_slot_for(egress_var.name, slot_kind);

      var_t local_egress_var         = egress_var;
      local_egress_var.name          = "hdr.egress_state.e" + slot_kind + "_" + std::to_string(slot);
      local_egress_var.original_name = local_egress_var.name;

      var_t slot_var = egress_var;
      slot_var.name  = "e" + slot_kind + "_" + std::to_string(slot);
      egress_state_hdr_vars.push(slot_var);
      egress_vars.push_back(local_egress_var);
      local_egress_vars_by_name.insert({egress_var.name, local_egress_var});

      const bool via_hash = is_state_word(var.name); // A state word: the copy must not slice it on the ALU.
      ingress_apply.indent();
      if (via_hash) {
        ingress_apply << "@in_hash { ";
      }
      ingress_apply << local_egress_var.name;
      ingress_apply << " = ";
      ingress_apply << var.name;
      ingress_apply << ";";
      ingress_apply << (via_hash ? " }\n" : "\n");
    }
  }

  ingress_vars.clear();
  ingress_vars.push();
  for (const var_t &var : egress_vars) {
    ingress_vars.insert_back(var, /*allow_duplicates=*/true);
  }

  coder_t *const enclosing_cut_coder = ingress_coder_at_cut;
  ingress_coder_at_cut               = &ingress_apply;

  const bool enclosing_in_egress                              = in_egress;
  const std::optional<code_path_t> enclosing_egress_code_path = active_egress_code_path;
  in_egress                                                   = true;
  active_egress_code_path                                     = egress_code_path;

  ingress_vars.push();
  visit(ep, next);
  ingress_vars.pop();

  in_egress               = enclosing_in_egress;
  active_egress_code_path = enclosing_egress_code_path;
  ingress_coder_at_cut    = enclosing_cut_coder;
  ingress_vars            = stack_backup;

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Ignore *node) { return EPVisitor::Action::doChildren; }

void TofinoSynthesizer::transpile_if_condition(const If::condition_t &condition) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL_APPLY);

  const auto sign_condition = [&](klee::ref<klee::Expr> minuend, klee::ref<klee::Expr> subtrahend, int sign) {
    const code_t sign_bit = transpile_difference_sign_32b(minuend, subtrahend);
    ingress.indent();
    ingress << "if (" << sign_bit << " == " << sign << ")";
  };

  switch (condition.phv_limitation_workaround.action_helper) {
  case If::ConditionActionHelper::None:
    // Materialize arithmetic operands the gateway can't evaluate (e.g. `count + 1`)
    // into metadata first; the transpiler then resolves them to those fields, so the
    // gateway compares simple fields/constants.
    for (const klee::ref<klee::Expr> &operand : condition.operands_to_materialize) {
      if (ingress_vars.get(operand)) {
        continue;
      }
      const code_t operand_code = transpiler.transpile(operand);
      const var_t operand_var   = alloc_var("cond_operand", operand, IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(operand_var);
      ingress.indent();
      ingress << operand_var.name << " = " << operand_code << ";\n";
    }
    ingress.indent();
    ingress << "if (";
    ingress << transpiler.transpile(condition.expr);
    ingress << ")";
    break;
  case If::ConditionActionHelper::CheckSignBitForLessThan32b:
    // a < b <=> (a - b)[31:31] == 1
    sign_condition(condition.phv_limitation_workaround.lhs, condition.phv_limitation_workaround.rhs, 1);
    break;
  case If::ConditionActionHelper::CheckSignBitForLessThanOrEqual32b:
    // a <= b <=> (b - a)[31:31] == 0
    sign_condition(condition.phv_limitation_workaround.rhs, condition.phv_limitation_workaround.lhs, 0);
    break;
  case If::ConditionActionHelper::CheckSignBitForGreaterThan32b:
    // a > b <=> (b - a)[31:31] == 1
    sign_condition(condition.phv_limitation_workaround.rhs, condition.phv_limitation_workaround.lhs, 1);
    break;
  case If::ConditionActionHelper::CheckSignBitForGreaterThanOrEqual32b:
    // a >= b <=> (a - b)[31:31] == 0
    sign_condition(condition.phv_limitation_workaround.lhs, condition.phv_limitation_workaround.rhs, 0);
    break;
  case If::ConditionActionHelper::CheckTopBitsForUnsignedLessThan32b: {
    // a < b, unsigned. The helper emits the difference's action before the gateway.
    const code_t less_than = transpile_unsigned_less_than_32b(condition.phv_limitation_workaround.lhs, condition.phv_limitation_workaround.rhs);
    ingress.indent();
    ingress << "if (" << less_than << ")";
  } break;
  case If::ConditionActionHelper::CheckTopBitsForUnsignedLessThanOrEqual32b: {
    // a <= b <=> !(b < a), unsigned
    const code_t less_than = transpile_unsigned_less_than_32b(condition.phv_limitation_workaround.rhs, condition.phv_limitation_workaround.lhs);
    ingress.indent();
    ingress << "if (!(" << less_than << "))";
  } break;
  }
}

// Unsigned `a < b` on 32 bits as a gateway condition. A gateway cannot range-compare 32-bit
// values, but it can match single bits: when the operands' top bits differ, the one with the
// top bit clear is the smaller; when they are equal, the difference cannot wrap and its sign bit
// is exact. The difference is computed ahead of the gateway (transpile_difference_sign_32b); a
// constant operand's top bit is folded here, so the gateway reads one bit per variable operand plus
// the sign bit.
code_t TofinoSynthesizer::transpile_unsigned_less_than_32b(klee::ref<klee::Expr> a, klee::ref<klee::Expr> b) {
  const code_t sign = transpile_difference_sign_32b(a, b);

  auto top_bit = [&](klee::ref<klee::Expr> operand) -> std::optional<bool> {
    if (LibCore::is_constant(operand)) {
      return (solver_toolbox.value_from_expr(operand) >> 31) & 1;
    }
    return {};
  };
  const std::optional<bool> a_top = top_bit(a);
  const std::optional<bool> b_top = top_bit(b);

  const code_t a_top_code = "(" + transpiler.transpile(a) + ")[31:31]";
  const code_t b_top_code = "(" + transpiler.transpile(b) + ")[31:31]";

  // a < b <=> (a_top == 0 && b_top == 1) || (a_top == b_top && sign == 1)
  if (a_top && b_top) {
    return (*a_top == *b_top) ? sign + " == 1" : (!*a_top ? "true" : "false");
  }
  if (b_top) {
    return *b_top ? "(" + a_top_code + " == 0 || " + sign + " == 1)" : "(" + a_top_code + " == 0 && " + sign + " == 1)";
  }
  if (a_top) {
    return *a_top ? "(" + b_top_code + " == 1 && " + sign + " == 1)" : "(" + b_top_code + " == 1 || " + sign + " == 1)";
  }
  return "((" + a_top_code + " == 0 && " + b_top_code + " == 1) || (" + a_top_code + " == 0 && " + b_top_code + " == 0 && " + sign + " == 1) || (" +
         a_top_code + " == 1 && " + b_top_code + " == 1 && " + sign + " == 1))";
}

// The sign bit of a - b on 32 bits, for a gateway to read. The difference goes into a 32-bit field
// of its own, in an action: written straight into a 1-bit field, `(a - b)[31:31]` comes out wrong
// when b is a constant (tofino/experiments/diff-sign-bit).
code_t TofinoSynthesizer::transpile_difference_sign_32b(klee::ref<klee::Expr> a, klee::ref<klee::Expr> b) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL_APPLY);

  // An operand that is itself computed gets a field first, in an action of its own: the gateway
  // reads the operands' top bits, and takes fields only ("condition expression too complex").
  for (const klee::ref<klee::Expr> &operand : {a, b}) {
    const code_t code = transpiler.transpile(operand);
    if (LibCore::is_constant(operand) || std::regex_match(code, std::regex("[A-Za-z_][A-Za-z0-9_.]*(\\[[0-9]+:[0-9]+\\])?"))) {
      continue;
    }
    const var_t field = alloc_var("compared", operand, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(field);
    transpile_action_decl(field.get_stem() + "_compute", {field.name + " = " + code + ";"});
    ingress.indent();
    ingress << field.get_stem() << "_compute();\n";
  }

  const var_t difference = alloc_var("difference", 32, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(difference);
  transpile_action_decl(difference.get_stem() + "_compute",
                        {difference.name + " = " + transpiler.transpile(a) + " - " + transpiler.transpile(b) + ";"});
  ingress.indent();
  ingress << difference.get_stem() << "_compute();\n";

  return difference.name + "[31:31]";
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::If *node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL_APPLY);

  emit_early_lookups_marker(ep_node);
  emit_shared_runs_before(ep_node);

  if (!node->get_materialized_operands().empty()) {
    emit_compute_run(ep, ep_node);
  }

  const std::vector<If::condition_t> &conditions = node->get_conditions();
  const std::vector<EPNode *> &children          = ep_node->get_children();
  assert(children.size() == 2 && "If node must have 2 children");

  const EPNode *then_node = children[0];
  const EPNode *else_node = children[1];

  if (conditions.size() == 1 && node->get_alternatives().empty()) {
    const If::condition_t &condition = conditions[0];

    transpile_if_condition(condition);
    ingress << "{\n";

    ingress.inc();
    ingress_vars.push();
    visit(ep, then_node);
    ingress_vars.pop();
    ingress.dec();

    ingress.indent();
    ingress.stream << "} else {\n";

    ingress.inc();
    ingress_vars.push();
    visit(ep, else_node);
    ingress_vars.pop();
    ingress.dec();

    ingress.indent();
    ingress << "}\n";

    emit_shared_runs_after(ep_node);

    return EPVisitor::Action::skipChildren;
  }

  const std::vector<size_t> sizes = node->get_alternatives().empty() ? std::vector<size_t>{conditions.size()} : node->get_alternatives();

  // Conditions the search found one stage of gateways for: one if with the whole condition. A
  // bool set by a gateway per alternative costs two stages more (tofino/experiments/gateway-or).
  if (!node->stores_flag()) {
    ingress.indent();
    ingress << "if (";
    size_t first = 0;
    for (size_t a = 0; a < sizes.size(); a++) {
      ingress << (a == 0 ? "" : " || ") << "(";
      for (size_t i = first; i < first + sizes[a]; i++) {
        ingress << (i == first ? "" : " && ") << "(" << transpiler.transpile(conditions[i].expr) << ")";
      }
      ingress << ")";
      first += sizes[a];
    }
    ingress << ") {\n";

    ingress.inc();
    ingress_vars.push();
    visit(ep, then_node);
    ingress_vars.pop();
    ingress.dec();

    ingress.indent();
    ingress << "} else {\n";

    ingress.inc();
    ingress_vars.push();
    visit(ep, else_node);
    ingress_vars.pop();
    ingress.dec();

    ingress.indent();
    ingress << "}\n";

    emit_shared_runs_after(ep_node);
    return EPVisitor::Action::skipChildren;
  }

  // The flag is false on the paths that miss every ladder only through the metadata's implicit
  // zero: bf-p4c drops the `= false`. Overlaid with another field, the zero becomes a write in the
  // branch holding the ladder, ordered after every reader of that field, even one on the other
  // branch of an enclosing if, and bf-p4c 9.13.4 aborts ("Metadata initialization analysis
  // incorrect. Live ranges between ... overlap").
  const var_t cond_var = alloc_var("cond", solver_toolbox.exprBuilder->True(), FORCE_BOOL | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(cond_var);
  declare_no_overlay(cond_var);
  ingress.indent();
  ingress << cond_var.name << " = false;\n";

  // Each alternative is a ladder of its conditions that sets the flag at the bottom: the flag is
  // set when any ladder is gone down to the end.
  size_t first = 0;
  for (size_t size : sizes) {
    for (size_t i = first; i < first + size; i++) {
      transpile_if_condition(conditions[i]);
      ingress << "{\n";
      ingress.inc();
    }

    ingress.indent();
    ingress << cond_var.name << " = true;\n";

    for (size_t i = 0; i < size; i++) {
      ingress.dec();
      ingress.indent();
      ingress << "}\n";
    }

    first += size;
  }

  ingress.indent();
  ingress << "if (";
  ingress << cond_var.name;
  ingress << ") {\n";

  ingress.inc();
  ingress_vars.push();
  visit(ep, then_node);
  ingress_vars.pop();
  ingress.dec();

  ingress.indent();
  ingress << "} else {\n";

  ingress.inc();
  ingress_vars.push();
  visit(ep, else_node);
  ingress_vars.pop();
  ingress.dec();

  ingress.indent();
  ingress << "}\n";

  emit_shared_runs_after(ep_node);

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ParserCondition *node) {
  const bdd_node_id_t id = node->get_node()->get_id();
  parser_vars[id]        = ingress_vars.squash_hdrs_only();

  const std::vector<EPNode *> &children = ep_node->get_children();
  assert(children.size() == 2 && "ParserCondition must have 2 children");

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  guard_conditions[ep_node->get_id()] = parser_condition_flag(id) + " == 1";
  ingress_apply.indent();
  ingress_apply << "if (" << parser_condition_flag(id) << " == 1) {\n";
  ingress_apply.inc();
  ingress_vars.push();
  visit(ep, children[0]);
  ingress_vars.pop();
  ingress_apply.dec();

  ingress_apply.indent();
  ingress_apply << "} else {\n";
  ingress_apply.inc();
  ingress_vars.push();
  visit(ep, children[1]);
  ingress_vars.pop();
  ingress_apply.dec();

  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::skipChildren;
}

code_t TofinoSynthesizer::parser_condition_flag(bdd_node_id_t id) const { return (in_egress ? "eg_md.pc_" : "meta.pc_") + std::to_string(id); }

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Then *node) { return EPVisitor::Action::doChildren; }

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Else *node) { return EPVisitor::Action::doChildren; }

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Forward *node) {
  flag_pending_checksum();

  // Past a crossing the port still has to be written in ingress. The crossing only happened where
  // this device was computable there, so the expression resolves.
  coder_t &ingress = (in_egress && ingress_coder_at_cut) ? *ingress_coder_at_cut : get(MARKER_INGRESS_CONTROL_APPLY);
  transpile_forward(ingress, node->get_dst_device());

  if (in_egress) {
    // The packet leaves from here, so the headers carrying data-plane state must not be
    // deparsed. The ingress could not drop them: its own deparser still had to hand them to the
    // egress parser, which extracts them unconditionally.
    coder_t &egress = get(MARKER_INGRESS_CONTROL_APPLY);
    egress.indent();
    egress << "hdr.recirc.setInvalid();\n";
    egress.indent();
    egress << "hdr.egress_state.setInvalid();\n";
    if (!carried_slots.empty()) {
      egress.indent();
      egress << "hdr.st.setInvalid();\n";
    }
  }

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::transpile_forward(coder_t &ingress, klee::ref<klee::Expr> dst_device) {
  code_t dst_device_code = transpiler.transpile(dst_device);

  // Kind of a hack, and I'm not sure it will work all the time. But for now it does the trick.
  const std::optional<var_t> dst_device_var = ingress_vars.get(dst_device);
  if (dst_device_var.has_value() && dst_device_var->is_header_field) {
    dst_device_code = transpiler.swap_endianness(dst_device_code, dst_device->getWidth());
  }

  // A device taken from a packet word next to a hash chain goes through the hash unit: an ALU op
  // reading the word would tie it to the chain's sliced cluster.
  const bool via_hash = !state_slots_used.empty() && dst_device_code.find("hdr.hdr") != code_t::npos;
  ingress.indent();
  if (via_hash) {
    ingress << "@in_hash { nf_dev[15:0] = " << dst_device_code << "; }\n";
  } else {
    ingress << "nf_dev[15:0] = " << dst_device_code << ";\n";
  }
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Drop *node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL_APPLY);

  ingress.indent();
  if (in_egress) {
    ingress << "ig_intr_dprs_md.drop_ctl = 1;\n";
    return EPVisitor::Action::doChildren;
  }
  ingress << "fwd_op = fwd_op_t.DROP;\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ParserReject *node) {
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Broadcast *node) {
  panic("TODO: Broadcast");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ParserExtraction *node) {
  const klee::ref<klee::Expr> hdr_expr                       = node->get_hdr();
  const std::vector<klee::ref<klee::Expr>> &hdr_fields_guess = node->get_hdr_fields_guess();

  ingress_vars.push();

  var_t hdr;
  bool already_allocated = false;

  if (std::optional<var_t> allocated_hdr = hdr_vars.get_exact(hdr_expr)) {
    hdr               = *allocated_hdr;
    already_allocated = true;
  } else {
    const code_t hdr_name = create_unique_name("hdr");
    hdr                   = alloc_var("hdr." + hdr_name, hdr_expr, EXACT_NAME | HEADER);
  }

  const code_t hdr_name = hdr.split_by_dot()[1];

  // The field boundaries come from wherever the program happens to read the chunk, so a protocol
  // field read whole in one place and by the octet in another arrives split: the
  // TCP sequence number and both IPv4 addresses came out as 24 + 8. A field split that way can
  // never be written in one container operation -- a Tofino ALU writes whole containers -- and
  // bf-p4c could not slice the resulting supercluster at all.
  //
  // Coalesce a run of adjacent fields back into one naturally-aligned 2 or 4 byte field. The
  // merged field's expression is the concatenation of the parts, which is exactly what the
  // program computes when it reads them together, so that read now resolves to the single field;
  // each part stays reachable as a slice of it.
  //
  // Bit numbering flips here: klee keeps field 0 in the low bits, while a P4 header field is in
  // network order with field 0 at the top, so a part's slice bounds count down from the width.
  struct emitted_field_t {
    std::vector<klee::ref<klee::Expr>> parts;
    bits_t width;
  };

  std::vector<emitted_field_t> emitted;
  {
    // Merging alone is not enough, because a guessed field can straddle a boundary a read needs.
    // Measured on a TCP header whose guess is [16][16][24][8][24][24][48]: the 32-bit
    // acknowledgement occupies bytes 8..11 but the guess puts a field at bytes 11..13, so no run of
    // whole fields sums to an aligned 4 bytes there and the header came out ...[24][24][48]. The
    // acknowledgement then had to be read as `data2 ++ data3[23:16]`, and bf-p4c rejects a concat
    // as an ALU operand ("read in a way too complex for the compiler to currently handle").
    //
    // So try whole-field merges first, exactly as before, and only when none fits allow the last
    // contributing field to be split, carrying its remainder forward. On that header this yields
    // [32][32][32][16][48] -- the layout the hand-fixed solution needed.
    std::vector<klee::ref<klee::Expr>> work(hdr_fields_guess.begin(), hdr_fields_guess.end());

    // A checksummed chunk's guessed fields are cut at the boundaries the deparser checksum needs
    // (checksum_boundaries), and no merge below crosses one.
    std::set<bytes_t> boundaries;
    if (const auto chunk_it = checksummed_chunks.find(chunk_key(node->get_hdr())); chunk_it != checksummed_chunks.end()) {
      boundaries = checksum_boundaries(chunk_it->second);
      bytes_t at = 0;
      for (size_t k = 0; k < work.size(); k++) {
        const bytes_t width = work[k]->getWidth() / 8;
        for (const bytes_t boundary : boundaries) {
          if (boundary > at && boundary < at + width) {
            klee::ref<klee::Expr> head;
            klee::ref<klee::Expr> tail;
            assert_or_panic(split_read(work[k], boundary - at, head, tail), "Cannot cut a guessed header field at a checksum boundary");
            work[k] = head;
            work.insert(work.begin() + k + 1, tail);
            break; // The tail is next.
          }
        }
        at += work[k]->getWidth() / 8;
      }
    }
    const auto crosses_boundary = [&boundaries](bytes_t from, bytes_t width) -> bool {
      for (const bytes_t boundary : boundaries) {
        if (boundary > from && boundary < from + width) {
          return true;
        }
      }
      return false;
    };

    bytes_t offset = 0;
    size_t i       = 0;
    while (i < work.size()) {
      size_t best_len   = 1;
      bits_t best_width = work[i]->getWidth();
      bool merged       = false;

      for (const bytes_t target : {4u, 2u}) {
        if (offset % target != 0 || crosses_boundary(offset, target)) {
          continue;
        }
        bits_t acc = 0;
        for (size_t j = i; j < work.size() && acc < target * 8; j++) {
          acc += work[j]->getWidth();
          if (acc == target * 8) {
            best_len   = j - i + 1;
            best_width = acc;
            merged     = true;
            break;
          }
        }
        if (merged) {
          break;
        }
      }

      for (const bytes_t target : {4u, 2u}) {
        if (merged || offset % target != 0 || crosses_boundary(offset, target)) {
          continue;
        }
        bits_t acc = 0;
        size_t j   = i;
        for (; j < work.size() && acc < target * 8; j++) {
          acc += work[j]->getWidth();
        }
        if (acc <= target * 8 || j == i) {
          continue;
        }
        // Never cut a guessed field that is already a width the target can hold. The guess comes
        // from where the program reads, so such a field is a protocol field: a 12-byte payload
        // is guessed 1,4,4,1,2 -- an opcode then a key and a value -- and aligning to four bytes
        // from the start of the header put the key and the value across two fields each. Reading
        // one then needs a slice, and a stateful ALU cannot write its result to an unaligned one
        // ("ATTACHED_OUTPUT_ILLEGAL_ALIGNMENT"). Leaving them whole costs only that the fields
        // after the opcode are not four-byte aligned, which PHV allocation is free to do.
        const bits_t victim = work[j - 1]->getWidth();
        if (victim == 8 || victim == 16 || victim == 32) {
          continue;
        }

        // work[j - 1] overshoots: keep the bytes that complete this field and push the rest back.
        const bits_t overshoot = acc - target * 8;
        const bits_t keep      = victim - overshoot;
        if (keep == 0 || keep % 8 != 0) {
          continue;
        }
        klee::ref<klee::Expr> head;
        klee::ref<klee::Expr> tail;
        if (!split_read(work[j - 1], keep / 8, head, tail)) {
          continue;
        }
        work[j - 1] = head;
        work.insert(work.begin() + j, tail);
        best_len   = j - i;
        best_width = target * 8;
        merged     = true;
        break;
      }

      emitted_field_t field{{}, best_width};
      for (size_t j = i; j < i + best_len; j++) {
        field.parts.push_back(work[j]);
      }
      emitted.push_back(field);
      offset += best_width / 8;
      i += best_len;
    }
  }

  std::vector<var_t> hdr_data;
  hdr_fields_by_hdr[chunk_key(node->get_hdr())].clear();
  bytes_t hdr_offset = 0;
  for (const emitted_field_t &field : emitted) {
    const code_t field_name    = "hdr." + hdr_name + ".data" + std::to_string(hdr_data.size());
    klee::ref<klee::Expr> full = LibCore::concat_exprs(field.parts);
    const var_t var            = alloc_var(field_name, full, EXACT_NAME | HEADER_FIELD);
    hdr_data.push_back(var);
    hdr_fields_by_hdr[chunk_key(node->get_hdr())].push_back({hdr_offset, field.width, var.name});
    hdr_offset += field.width / 8;

    if (field.parts.size() == 1) {
      continue;
    }

    // Each part, as a slice of the field that now contains it.
    bits_t high = field.width;
    for (const klee::ref<klee::Expr> &part : field.parts) {
      const bits_t low        = high - part->getWidth();
      const code_t slice_name = field_name + "[" + std::to_string(high - 1) + ":" + std::to_string(low) + "]";
      alloc_var(slice_name, part, EXACT_NAME | HEADER_FIELD);
      high = low;
    }
  }

  if (!already_allocated) {
    coder_t &custom_hdrs = get(MARKER_CUSTOM_HEADERS);
    custom_hdrs.indent();
    custom_hdrs << "header " << hdr_name << "_h {\n";

    custom_hdrs.inc();
    for (const var_t &field : hdr_data) {
      custom_hdrs.indent();
      custom_hdrs << TofinoSynthesizer::Transpiler::type_from_expr(field.expr) << " " << field.get_stem() << ";\n";
    }

    custom_hdrs.dec();
    custom_hdrs.indent();
    custom_hdrs << "}\n";

    coder_t &ingress_hdrs = get(MARKER_INGRESS_HEADERS);
    ingress_hdrs.indent();
    ingress_hdrs << hdr_name << "_h " << hdr_name << ";\n";

    // The ports chunk of a partial checksum site: the rest of the L4 header follows it on the
    // wire, one header per protocol, so the deparser can write the checksum it holds.
    if (const auto chunk_it = checksummed_chunks.find(chunk_key(node->get_hdr()));
        chunk_it != checksummed_chunks.end() && !chunk_it->second.is_ip && chunk_it->second.length == 4) {
      custom_hdrs.indent();
      custom_hdrs << "header " << hdr_name << "_udp_rest_h {\n  bit<16> len;\n  bit<16> csum;\n}\n";
      custom_hdrs.indent();
      custom_hdrs << "header " << hdr_name
                  << "_tcp_rest_h {\n  bit<32> seq;\n  bit<32> ack;\n  bit<16> off_flags;\n  bit<16> window;\n  bit<16> csum;\n  bit<16> urg;\n}\n";
      ingress_hdrs.indent();
      ingress_hdrs << hdr_name << "_udp_rest_h " << hdr_name << "_udp_rest;\n";
      ingress_hdrs.indent();
      ingress_hdrs << hdr_name << "_tcp_rest_h " << hdr_name << "_tcp_rest;\n";
    }
  }

  coder_t &ingress_apply              = get(MARKER_INGRESS_CONTROL_APPLY);
  guard_conditions[ep_node->get_id()] = hdr.name + ".isValid()";
  ingress_apply.indent();
  ingress_apply << "if(" << hdr.name << ".isValid()) {\n";

  ingress_apply.inc();

  parser_vars[node->get_node()->get_id()] = ingress_vars.squash_hdrs_only();

  assert(ep_node->get_children().size() == 1 && "ParserExtraction must have 1 child");
  visit(ep, ep_node->get_children()[0]);

  ingress_apply.dec();

  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_vars.pop();

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ChecksumUpdate *node) {
  // The deparser of the gress the packet leaves from recomputes both checksums when the flag is
  // set (emit_deparser_checksums), and the flag is set where the packet leaves
  // (flag_pending_checksum), since that can be another gress or pass: a SYN-ACK can be
  // checksummed in the egress and rewritten and forwarded on the recirculated pass in the ingress,
  // whose deparser has to do the update, after the rewrite. The L4 checksum covers the header
  // alone, the pseudo-header's length being the header's: right for a packet the data plane made
  // itself, such as that SYN-ACK, not for one carrying a payload, which would need the incremental
  // update from a parser residual.
  const auto site_it = checksum_headers_of.find(ep_node->get_id());
  if (site_it == checksum_headers_of.end()) {
    return EPVisitor::Action::doChildren; // Not a header the deparser can checksum (synthesize).
  }

  assert(ep_node->get_children().size() == 1 && "ChecksumUpdate must have 1 child");
  pending_checksum = site_it->second;
  visit(ep, ep_node->get_children()[0]);
  pending_checksum.reset();
  return EPVisitor::Action::skipChildren;
}

void TofinoSynthesizer::flag_pending_checksum() {
  if (!pending_checksum) {
    return;
  }

  coder_t &apply  = get(MARKER_INGRESS_CONTROL_APPLY);
  const code_t md = in_egress ? "eg_md." : "meta.";

  apply.indent();
  apply << md << "redo_checksum = 1;\n";
  apply.indent();
  apply << md << "l4_len = 16w" << checksummed_chunks.at(pending_checksum->l4_hdr).length << ";\n";

  std::optional<checksum_site_t> &site = in_egress ? egress_checksum_site : ingress_checksum_site;
  if (site) {
    assert_or_panic(site->ip_hdr == pending_checksum->ip_hdr && site->l4_hdr == pending_checksum->l4_hdr,
                    "Checksum updates of different headers in one gress");
  } else {
    site = pending_checksum;
  }
}

// The byte offsets inside a checksummed chunk at which one field has to end and another start:
// around the checksum, which the deparser writes whole, and in the IPv4 header around the
// protocol, which the L4 pseudo-header reads whole (the ttl before it then comes out whole too).
std::set<bytes_t> TofinoSynthesizer::checksum_boundaries(const checksummed_chunk_t &chunk) {
  if (chunk.is_ip) {
    return {8, 9, 10, 12};
  }
  switch (chunk.length) {
  case 20:
    return {16, 18}; // TCP
  case 8:
    return {6, 8}; // UDP
  case 4:
    return {}; // The ports alone: the checksum sits in the rest of the header, parsed after them.
  }
  panic("Checksummed L4 header of %u bytes: neither TCP nor UDP", chunk.length);
}

std::optional<TofinoSynthesizer::checksum_site_t> TofinoSynthesizer::partial_checksum_site_of(const code_t &l4_chunk) const {
  for (const auto &[ep_node, site] : checksum_headers_of) {
    if (site.partial && site.l4_hdr == l4_chunk) {
      return site;
    }
  }
  return std::nullopt;
}

std::optional<TofinoSynthesizer::checksum_site_t> TofinoSynthesizer::partial_checksum_site_of_ip(const code_t &ip_chunk) const {
  for (const auto &[ep_node, site] : checksum_headers_of) {
    if (site.partial && site.ip_hdr == ip_chunk) {
      return site;
    }
  }
  return std::nullopt;
}

code_t TofinoSynthesizer::hdr_field_list(const std::vector<hdr_field_t> &fields, bytes_t from, bytes_t to) {
  code_t joined;
  bytes_t at = from;
  for (const hdr_field_t &field : fields) {
    if (field.offset == at && field.offset + field.width / 8 <= to) {
      joined += (joined.empty() ? "" : ", ") + field.name;
      at = field.offset + field.width / 8;
    }
  }
  assert_or_panic(at == to, "No whole header fields for bytes [%u, %u) of a checksummed header", from, to);
  return joined;
}

code_t TofinoSynthesizer::hdr_field_slice(const std::vector<hdr_field_t> &fields, bytes_t byte) {
  for (const hdr_field_t &field : fields) {
    const bytes_t end = field.offset + field.width / 8;
    if (field.offset <= byte && byte < end) {
      const bits_t low = (end - 1 - byte) * 8;
      return field.name + "[" + std::to_string(low + 7) + ":" + std::to_string(low) + "]";
    }
  }
  panic("No header field holds byte %u", byte);
}

void TofinoSynthesizer::emit_deparser_checksums(bool egress) {
  const std::optional<checksum_site_t> &site = egress ? egress_checksum_site : ingress_checksum_site;
  if (!site) {
    return;
  }
  if (site->partial) {
    emit_incremental_checksums(egress, *site);
    return;
  }

  const code_t md                       = egress ? "eg_md." : "meta.";
  const std::vector<hdr_field_t> &ip    = hdr_fields_by_hdr.at(site->ip_hdr);
  const std::vector<hdr_field_t> &l4    = hdr_fields_by_hdr.at(site->l4_hdr);
  const std::set<bytes_t> l4_boundaries = checksum_boundaries(checksummed_chunks.at(site->l4_hdr));
  const bytes_t l4_csum                 = *l4_boundaries.begin();

  // The fields covering the bytes [from, to), whole, in order.
  const auto fields_between = [](const std::vector<hdr_field_t> &fields, bytes_t from, bytes_t to) -> std::vector<code_t> {
    std::vector<code_t> names;
    bytes_t at = from;
    for (const hdr_field_t &field : fields) {
      if (field.offset == at && field.offset + field.width / 8 <= to) {
        names.push_back(field.name);
        at = field.offset + field.width / 8;
      }
    }
    assert_or_panic(at == to, "No whole header fields for bytes [%u, %u) of a checksummed header", from, to);
    return names;
  };
  const auto list = [](const std::vector<code_t> &names) -> code_t {
    code_t joined;
    for (const code_t &name : names) {
      joined += (joined.empty() ? "" : ", ") + name;
    }
    return joined;
  };
  const auto concat = [](std::vector<code_t> a, const std::vector<code_t> &b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };

  const std::vector<code_t> ip_csum       = fields_between(ip, 10, 12);
  const std::vector<code_t> l4_csum_field = fields_between(l4, l4_csum, l4_csum + 2);
  assert(ip_csum.size() == 1 && l4_csum_field.size() == 1 && "Checksum fields not whole");

  coder_t &metadata = code_template.get(egress ? MARKER_EGRESS_METADATA : MARKER_INGRESS_METADATA);
  metadata.indent();
  metadata << "bit<1> redo_checksum;\n";
  metadata.indent();
  metadata << "bit<16> l4_len;\n";

  coder_t &init = code_template.get(egress ? MARKER_EGRESS_PARSER_START : MARKER_INGRESS_APPLY_START);
  init.indent();
  init << md << "redo_checksum = 0;\n";

  coder_t &decl = code_template.get(egress ? MARKER_EGRESS_DEPARSER : MARKER_INGRESS_DEPARSER);
  decl.indent();
  decl << "Checksum() ipv4_checksum;\n";
  decl.indent();
  decl << "Checksum() l4_checksum;\n";

  coder_t &apply = code_template.get(egress ? MARKER_EGRESS_DEPARSER_APPLY : MARKER_INGRESS_DEPARSER_APPLY);
  apply.indent();
  apply << "if (" << md << "redo_checksum == 1) {\n";
  apply.inc();
  apply.indent();
  apply << ip_csum[0] << " = ipv4_checksum.update({" << list(concat(fields_between(ip, 0, 10), fields_between(ip, 12, 20))) << "});\n";
  apply.indent();
  apply << l4_csum_field[0] << " = l4_checksum.update({" << list(fields_between(ip, 12, 20)) << ", 8w0, " << list(fields_between(ip, 9, 10)) << ", "
        << md << "l4_len, " << list(concat(fields_between(l4, 0, l4_csum), fields_between(l4, l4_csum + 2, l4.back().offset + l4.back().width / 8)))
        << "});\n";
  apply.dec();
  apply.indent();
  apply << "}\n";
}

// A partial site (checksum_site_t::partial): the IPv4 checksum recomputed over its whole header
// as usual; the L4 one, whose header the parser only has the ports and the rest of, updated from
// the residual the parser left of the original (transpile_parser) with the fields a rewrite may
// have changed added back. Two Checksum instances, one per protocol's rest header: an instance
// updates one field.
void TofinoSynthesizer::emit_incremental_checksums(bool egress, const checksum_site_t &site) {
  assert_or_panic(!egress, "An incremental checksum update is emitted in the ingress only");
  const std::vector<hdr_field_t> &ip = hdr_fields_by_hdr.at(site.ip_hdr);
  const std::vector<hdr_field_t> &l4 = hdr_fields_by_hdr.at(site.l4_hdr);
  const code_t ports                 = l4.front().name.substr(0, l4.front().name.rfind('.'));

  coder_t &metadata = code_template.get(MARKER_INGRESS_METADATA);
  metadata.indent();
  metadata << "bit<1> redo_checksum;\n";
  metadata.indent();
  metadata << "bit<16> l4_len;\n";
  for (const code_t &proto : {code_t("udp"), code_t("tcp")}) {
    metadata.indent();
    metadata << "bit<16> " << proto << "_residual;\n";
  }

  coder_t &init = code_template.get(MARKER_INGRESS_APPLY_START);
  init.indent();
  init << "meta.redo_checksum = 0;\n";

  coder_t &parser_decl = code_template.get(MARKER_INGRESS_PARSER_DECLARATIONS);
  coder_t &decl        = code_template.get(MARKER_INGRESS_DEPARSER);
  decl.indent();
  decl << "Checksum() ipv4_checksum;\n";
  for (const code_t &proto : {code_t("udp"), code_t("tcp")}) {
    parser_decl.indent();
    parser_decl << "Checksum() " << proto << "_checksum;\n";
    decl.indent();
    decl << "Checksum() " << proto << "_checksum;\n";
  }

  // Unconditional: the ingress deparser may not branch on metadata (bf-p4c: "must be intrinsic
  // metadata"), and it need not, since a checksum recomputed over unchanged fields is the
  // original. The flag flag_pending_checksum sets is left for the whole-header path.
  coder_t &apply = code_template.get(MARKER_INGRESS_DEPARSER_APPLY);
  apply.indent();
  apply << "if (" << ip.front().name.substr(0, ip.front().name.rfind('.')) << ".isValid()) {\n";
  apply.inc();
  apply.indent();
  apply << hdr_field_list(ip, 10, 12) << " = ipv4_checksum.update({" << hdr_field_list(ip, 0, 10) << ", " << hdr_field_list(ip, 12, 20) << "});\n";
  for (const code_t &proto : {code_t("udp"), code_t("tcp")}) {
    const code_t rest = ports + "_" + proto + "_rest";
    apply.indent();
    apply << "if (" << rest << ".isValid()) {\n";
    apply.inc();
    apply.indent();
    apply << rest << ".csum = " << proto << "_checksum.update({" << hdr_field_list(ip, 12, 20) << ", " << hdr_field_list(l4, 0, 4) << ", meta."
          << proto << "_residual});\n";
    apply.dec();
    apply.indent();
    apply << "}\n";
  }
  apply.dec();
  apply.indent();
  apply << "}\n";
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ModifyHeader *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  klee::ref<klee::Expr> hdr                  = node->get_hdr();
  const std::vector<expr_mod_t> &changes     = node->get_changes();
  const std::vector<expr_byte_swap_t> &swaps = node->get_swaps();

  std::unordered_set<bytes_t> bytes_already_dealt_with;
  std::vector<code_t> swap_assignments;

  // The swaps arrive as byte pairs. Emitting one `swap()` per byte forces byte-granular PHV
  // slicing on both fields, which drags their neighbours into the same container group until
  // bf-p4c cannot satisfy the action constraints. Consecutive pairs that together make up two
  // whole header fields are one field swap instead; the rest stay byte-wise.
  std::vector<expr_byte_swap_t> ordered(swaps.begin(), swaps.end());
  std::sort(ordered.begin(), ordered.end(), [](const expr_byte_swap_t &a, const expr_byte_swap_t &b) { return a.byte0 < b.byte0; });

  for (size_t i = 0; i < ordered.size();) {
    size_t run = 1;
    while (i + run < ordered.size() && ordered[i + run].byte0 == ordered[i].byte0 + run && ordered[i + run].byte1 == ordered[i].byte1 + run) {
      run++;
    }

    // Longest prefix of the run that names two whole fields.
    size_t width = run;
    for (; width > 1; width--) {
      const klee::ref<klee::Expr> a    = solver_toolbox.exprBuilder->Extract(hdr, ordered[i].byte0 * 8, width * 8);
      const klee::ref<klee::Expr> b    = solver_toolbox.exprBuilder->Extract(hdr, ordered[i].byte1 * 8, width * 8);
      const std::optional<var_t> a_var = ingress_vars.get_hdr(a);
      const std::optional<var_t> b_var = ingress_vars.get_hdr(b);
      if (!a_var || !b_var || a_var->name.find('[') != code_t::npos || b_var->name.find('[') != code_t::npos) {
        continue; // Not whole fields: a sliced name means we only caught part of one.
      }
      coder_t swap_assignment;
      swap_assignment << "swap" << (width * 8) << "(" << a_var->name << ", " << b_var->name << ");";
      swap_assignments.push_back(swap_assignment.dump());
      break;
    }

    // Both halves inside one field (swapping the two ports of a TCP header, say) is not a swap of
    // two fields but a rotation of one: writing it that way keeps the field whole.
    if (width == 1 && ordered[i].byte1 == ordered[i].byte0 + run) {
      const bits_t full                = 2 * run * 8;
      const klee::ref<klee::Expr> both = solver_toolbox.exprBuilder->Extract(hdr, ordered[i].byte0 * 8, full);
      const std::optional<var_t> f     = ingress_vars.get_hdr(both);
      if (f && f->name.find('[') == code_t::npos) {
        coder_t swap_assignment;
        swap_assignment << f->name << " = " << f->name << "[" << (full / 2 - 1) << ":0] ++ " << f->name << "[" << (full - 1) << ":" << (full / 2)
                        << "];";
        swap_assignments.push_back(swap_assignment.dump());
        width = run;
      }
    }

    if (width == 1) {
      for (size_t k = 0; k < run; k++) {
        const klee::ref<klee::Expr> byte0_expr = solver_toolbox.exprBuilder->Extract(hdr, ordered[i + k].byte0 * 8, 8);
        const klee::ref<klee::Expr> byte1_expr = solver_toolbox.exprBuilder->Extract(hdr, ordered[i + k].byte1 * 8, 8);
        const std::optional<var_t> byte0_var   = ingress_vars.get_hdr(byte0_expr);
        const std::optional<var_t> byte1_var   = ingress_vars.get_hdr(byte1_expr);
        assert(byte0_var.has_value() && "Byte0 not found");
        assert(byte1_var.has_value() && "Byte1 not found");
        coder_t swap_assignment;
        swap_assignment << "swap(" << byte0_var->name << ", " << byte1_var->name << ");";
        swap_assignments.push_back(swap_assignment.dump());
      }
      width = run;
    }

    for (size_t k = 0; k < width; k++) {
      bytes_already_dealt_with.insert(ordered[i + k].byte0);
      bytes_already_dealt_with.insert(ordered[i + k].byte1);
    }
    i += width;
  }

  // Materialize computed values written to the header (e.g. the LC-corrected estimate
  // `lc_offset - ln`) into metadata vars first, so the byte-level field assignments
  // below reference a bound variable instead of trying to bit-slice an un-materialized
  // arithmetic expression. Values that are already bound vars (e.g. a divide quotient)
  // are skipped and coalesced directly by the loop.
  std::unordered_set<std::string> materialized_bases;
  for (const expr_mod_t &mod : changes) {
    if (mod.expr->getKind() != klee::Expr::Extract || ingress_vars.get(mod.expr)) {
      continue;
    }
    klee::ref<klee::Expr> base = mod.expr->getKid(0);
    if (ingress_vars.get(base)) {
      continue;
    }
    switch (base->getKind()) {
    case klee::Expr::Add:
    case klee::Expr::Sub:
    case klee::Expr::Mul:
    case klee::Expr::UDiv:
    case klee::Expr::Shl:
    case klee::Expr::LShr:
    case klee::Expr::And:
    case klee::Expr::Or:
    case klee::Expr::Xor:
      break;
    default:
      continue;
    }
    if (!materialized_bases.insert(expr_to_string(base)).second) {
      continue;
    }
    klee::ref<klee::Expr> emitted           = base;
    const klee::ref<klee::Expr> narrowed_op = narrow_widened_bitop(base);
    if (!narrowed_op.isNull()) {
      emitted = narrowed_op;
    }

    const code_t base_code = transpiler.transpile(emitted);
    const var_t base_var   = alloc_var("hdr_val", emitted, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(base_var);
    // In an action of its own: for a bare assignment in the apply block bf-p4c synthesizes the
    // action itself and then refuses an add of a wide constant in it ("multiple action data
    // parameters", an `ack - 1` in the egress); the same statement in a named
    // action compiles (tofino/experiments/compute/addc2.p4).
    {
      const code_t action_name = base_var.name.substr(base_var.name.rfind('.') + 1) + "_calc";
      coder_t &control         = get(MARKER_INGRESS_CONTROL);
      // A value that reads a slot of a hash chain is computed by the hash unit, as the ground
      // truth computes such a value (`data2 = ctime ^ v0 ^ ...` in @in_hash): an ALU op would tie
      // this metadata field to the chain's sliced cluster. The hash unit takes an xor or a
      // layout of fields; an add of a slot stays an ALU op.
      const std::optional<std::string> op = LibBDD::unrolled_op_name(emitted);
      const bool via_hash =
          (base_code.find("hdr.st.") != std::string::npos || base_code.find("hdr.sc.") != std::string::npos) && (!op || *op == "op_xor");
      control.indent();
      control << "action " << action_name << "() { " << (via_hash ? "@in_hash { " : "") << base_var.name << " = " << base_code << ";"
              << (via_hash ? " }" : "") << " }\n";
      control << "\n";
      ingress_apply.indent();
      ingress_apply << action_name << "();\n";
    }

    // The field assembly below looks the value up by the low bytes of the original wide
    // expression, so give those the narrowed variable's name too.
    if (!narrowed_op.isNull()) {
      // EXACT_NAME only: base_var.name already carries the metadata prefix, and IS_INGRESS_METADATA
      // would prepend a second one.
      const klee::ref<klee::Expr> low_bytes = LibCore::solver_toolbox.exprBuilder->Extract(base, 0, emitted->getWidth());
      alloc_var(base_var.name, low_bytes, EXACT_NAME);
    }
  }

  std::vector<code_t> assignments;

  // Bytes that together fill a whole header field are emitted as one assignment. Writing a field
  // byte by byte makes bf-p4c slice its container, and that slicing then propagates into
  // everything computed from the field; on one solution it crashed the compiler outright
  // (tofino/experiments/compute/README.md), and on another it left the ALU unable to write the field
  // at all, since an ALU writes whole containers. A field's klee offset 0 is its most significant
  // byte, so an all-constant field folds to a literal and any other one to the bytes concatenated
  // in klee order.
  for (const bits_t field_width : {64u, 48u, 40u, 32u, 24u, 16u}) {
    const bytes_t field_bytes = field_width / 8;

    for (const expr_mod_t &mod : changes) {
      if (mod.width != 8 || bytes_already_dealt_with.contains(mod.offset / 8)) {
        continue;
      }

      for (bits_t first = 0; first < field_width; first += 8) {
        if (first > mod.offset) {
          break;
        }
        const bits_t field_offset = mod.offset - first;
        if (field_offset + field_width > hdr->getWidth()) {
          continue;
        }

        const std::optional<var_t> field = ingress_vars.get_hdr(solver_toolbox.exprBuilder->Extract(hdr, field_offset, field_width));
        if (!field || field->size != field_width || field->is_slice()) {
          continue;
        }

        // Every byte of the field must be written here, and none of them already handled.
        std::vector<const expr_mod_t *> field_bytes_written(field_bytes, nullptr);
        for (const expr_mod_t &candidate : changes) {
          if (candidate.width != 8 || candidate.offset < field_offset || candidate.offset >= field_offset + field_width) {
            continue;
          }
          field_bytes_written[(candidate.offset - field_offset) / 8] = &candidate;
        }

        // A field written only in part is still emitted whole, reading its own untouched bytes
        // back: an ALU writes whole containers, so there is no way to write just a slice.
        bool any_written = false;
        bool usable      = true;
        for (const expr_mod_t *byte : field_bytes_written) {
          if (!byte) {
            continue;
          }
          any_written = true;
          usable &= !bytes_already_dealt_with.contains(byte->offset / 8);
        }
        if (!any_written || !usable) {
          continue;
        }

        bool all_constant = true;
        for (const expr_mod_t *byte : field_bytes_written) {
          all_constant &= byte != nullptr && is_constant(byte->expr);
        }

        // Byte at klee offset p sits at the field's bits [width-1-p : width-8-p], so offset 0 is
        // the field's most significant byte and the bytes concatenate in their klee order.
        // When every byte is written and they reassemble a value we already hold, write that value
        // rather than a concatenation of its own bytes: the concat is the identity, but bf-p4c
        // reads it as one PHV source per byte and rejects the action -- measured as
        // `hdr.hdr2.data1 = meta.hdr_val0[31:24] ++ ... ++ meta.hdr_val0[7:0]`.
        std::optional<var_t> whole_var;
        if (!all_constant) {
          bool every_byte_written = true;
          for (bytes_t b = 0; b < field_bytes; b++) {
            every_byte_written &= field_bytes_written[b] != nullptr;
          }
          if (every_byte_written) {
            std::vector<klee::ref<klee::Expr>> parts;
            for (bytes_t b = 0; b < field_bytes; b++) {
              parts.push_back(field_bytes_written[b]->expr);
            }
            // parts[0] is the field's most significant byte, which concat_exprs puts at the high
            // end only with left_to_right = false: a value the NF wrote in network order
            // (a computed value). A vector cell it copied in host order (a stored
            // value, a memcpy) reassembles the other way round, and it is the same var to write:
            // the cell was filled from the packet's bytes as they lie (a register write reads the
            // field whole), so writing it back whole puts them back. Written byte by byte as the
            // host-order copy reads, the GET's reply came back byte-reversed from the PUT's value.
            // Only a cell copied as is: a number copied in host order (a client port,
            // meta.dev; an estimate computed from the cells) is a number, and its
            // bytes go out as the copy reads them.
            whole_var = ingress_vars.get(LibCore::concat_exprs(parts, false));
            if (!whole_var) {
              const klee::ref<klee::Expr> as_stored = LibCore::concat_exprs(parts, true);
              if (is_plain_vector_read(as_stored)) {
                whole_var = ingress_vars.get(as_stored);
              }
            }
          }
        }

        // A packet header field is deparsed and `exact_containers`, so it cannot be split; copying
        // a state word into one needs a PHV source per slice the chain cut it into, against a
        // limit of two. Route it through the hash unit
        // (`@in_hash { hdr.hdr2.data2 = ctime ^ v0 ^ v1 ^ v2 ^ v3; }`). A metadata temporary or
        // a carried field is whole, and a plain move of it is an ALU move.
        const bool via_hash = whole_var.has_value() && is_state_word(whole_var->name);

        // Byte at klee offset p sits at the field's bits [width-1-p : width-8-p], so offset 0 is
        // the field's most significant byte and the bytes concatenate in their klee order.
        coder_t assignment;
        if (via_hash) {
          assignment << "@in_hash { ";
        }
        assignment << field->name;
        assignment << " = ";

        if (all_constant) {
          u64 value = 0;
          for (bytes_t b = 0; b < field_bytes; b++) {
            value |= solver_toolbox.value_from_expr(field_bytes_written[b]->expr) << (field_width - 8 - b * 8);
          }
          std::stringstream literal;
          literal << std::to_string(field_width) << "w0x" << std::hex << std::setfill('0') << std::setw(field_width / 4) << value;
          assignment << literal.str();
        } else {
          if (whole_var.has_value()) {
            assignment << whole_var->name;
          } else {
            // A run of written bytes that reassembles, the other way round, a vector cell's
            // slice the data plane holds (a register's value): that slice, whole, for the reason
            // the whole-field case has. A flow cell can keep the ports as the packet field
            // is (the register was written from the field), so the C's byte swap on the way
            // back, emitted byte by byte, put the internal port on the wire reversed.
            for (bytes_t b = 0; b < field_bytes;) {
              assignment << (b > 0 ? " ++ " : "");
              std::optional<std::pair<var_t, bytes_t>> slice; // The var and the run's length.
              for (bytes_t run = field_bytes - b; run >= 2 && !slice; run--) {
                bool written = true;
                std::vector<klee::ref<klee::Expr>> parts;
                for (bytes_t k = 0; k < run; k++) {
                  written &= field_bytes_written[b + k] != nullptr;
                  if (written) {
                    parts.push_back(field_bytes_written[b + k]->expr);
                  }
                }
                if (!written) {
                  continue;
                }
                const klee::ref<klee::Expr> as_stored = LibCore::concat_exprs(parts, true);
                if (!is_plain_vector_read(as_stored)) {
                  continue;
                }
                if (const std::optional<var_t> var = ingress_vars.get(as_stored); var && !var->is_slice()) {
                  slice = {*var, run};
                }
              }
              if (slice) {
                assignment << slice->first.name;
                b += slice->second;
                continue;
              }
              if (field_bytes_written[b]) {
                assignment << transpiler.transpile(field_bytes_written[b]->expr);
              } else {
                const bits_t high = field_width - 1 - b * 8;
                assignment << field->name << "[" << high << ":" << (high - 7) << "]";
              }
              b++;
            }
          }
        }

        assignment << ";";
        if (via_hash) {
          assignment << " }";
        }
        assignments.push_back(assignment.dump());

        for (const expr_mod_t *byte : field_bytes_written) {
          if (byte) {
            bytes_already_dealt_with.insert(byte->offset / 8);
          }
        }
        break;
      }
    }
  }

  for (size_t i = 0; i < changes.size(); i++) {
    const expr_mod_t &mod = changes[i];

    if (bytes_already_dealt_with.find(mod.offset / 8) != bytes_already_dealt_with.end()) {
      continue;
    }

    if (std::optional<var_t> var = ingress_vars.get(mod.expr)) {
      bytes_t matching_bytes = 0;
      for (bytes_t b = 0; b < var->original_size / 8; b++) {
        if (b + i >= changes.size() || changes[b + i].width != 8 || changes[b + i].offset != mod.offset + b * 8) {
          break;
        }

        std::optional<var_t> next_var = ingress_vars.get(changes[b + i].expr);
        if (!next_var.has_value() || next_var->original_name != var->original_name) {
          break;
        }

        matching_bytes++;
      }

      if (matching_bytes == var->original_size / 8) {
        klee::ref<klee::Expr> target_hdr_expr = solver_toolbox.exprBuilder->Extract(hdr, mod.offset, var->original_size);
        std::optional<var_t> target_hdr_var   = ingress_vars.get_hdr(target_hdr_expr);

        if (target_hdr_var.has_value()) {
          coder_t assignment;
          assignment << target_hdr_var->name;
          assignment << " = ";
          assignment << var->original_name;
          assignment << ";";

          assignments.push_back(assignment.dump());

          for (bytes_t b = 0; b < matching_bytes; b++) {
            bytes_already_dealt_with.insert(changes[b + i].offset / 8);
          }

          continue;
        }
      }
    }

    klee::ref<klee::Expr> target_hdr_expr = solver_toolbox.exprBuilder->Extract(hdr, mod.offset, mod.width);
    std::optional<var_t> target_hdr_var   = ingress_vars.get_hdr(target_hdr_expr);
    assert(target_hdr_var.has_value() && "Target hdr field not found");

    coder_t assignment;
    assignment << target_hdr_var->name;
    assignment << " = ";
    assignment << transpiler.transpile(mod.expr);
    assignment << ";";

    assignments.push_back(assignment.dump());

    bytes_already_dealt_with.insert(mod.offset / 8);
  }

  // The swaps and the field writes in one action, after the values they read are computed: as bare
  // statements each is a table of its own, and bf-p4c chains them (a SYN-ACK rewrite
  // took 4 egress stages more). A write through the hash unit stays outside, as an action takes
  // one @in_hash. So does one reading a variable local to the apply block (e.g.
  // `bit<32> quotient0 = divide_16_calc.execute(0);`), which an action cannot see: a plain
  // name, not a field path and not a call.
  static const std::regex local_name(R"((?:^|[^\w.])([A-Za-z_]\w*)\b(?![.(\w]))");
  const auto reads_local = [](const code_t &statement) { return std::regex_search(statement, local_name); };
  // One assembling a field from slices of another variable (e.g.
  // `data3 = hdr_val1[23:16] ++ hdr_val1[31:24] ++ ...`) goes through the hash unit, on its own:
  // each slice is a PHV source an ALU action would have to align with the field's bytes, which
  // only ever held when the PHV allocation happened to place them so ("too many sources" once
  // anything else moved), while the hash unit reads the bits in any arrangement and writes the
  // field whole. Slices of the field written are its own bytes, kept.
  static const std::regex assignment_parts(R"(^([\w.]+)(?:\[\d+:\d+\])?\s*=\s*(.*)$)");
  static const std::regex slice_read(R"(([A-Za-z_][\w.]*)\[\d+:\d+\])");
  const auto reads_other_slices = [](const code_t &statement) {
    std::smatch parts;
    if (!std::regex_match(statement, parts, assignment_parts)) {
      return false;
    }
    const code_t target = parts[1].str();
    const code_t rhs    = parts[2].str();
    for (std::sregex_iterator it(rhs.begin(), rhs.end(), slice_read), end; it != end; ++it) {
      if ((*it)[1].str() != target) {
        return true;
      }
    }
    return false;
  };
  std::vector<code_t> rewrite = swap_assignments;
  std::vector<code_t> bare;
  for (const code_t &assignment : assignments) {
    const bool in_hash = assignment.rfind("@in_hash", 0) == 0;
    if (!in_hash && reads_other_slices(assignment)) {
      bare.push_back("@in_hash { " + assignment + " }");
      continue;
    }
    const bool alone = in_hash || reads_local(assignment);
    (alone ? bare : rewrite).push_back(assignment);
  }
  const code_t rewrite_action_name = "rewrite_" + std::to_string(node->get_node()->get_id());
  transpile_action_decl(rewrite_action_name, rewrite);
  ingress_apply.indent();
  ingress_apply << rewrite_action_name << "();\n";
  for (const code_t &assignment : bare) {
    ingress_apply.indent();
    ingress_apply << assignment << "\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::MapTableLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID map_table_id                       = node->get_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> value              = node->get_value();
  const std::optional<symbol_t> hit              = node->get_hit();

  const MapTable *map_table = get_tofino_ds<MapTable>(ep, map_table_id);

  const bdd_node_id_t node_id = node->get_node()->get_id();
  const Table *table          = map_table->get_table(node_id);
  assert(table && "Table not found");

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, keys, {value}, false, keys_vars);
  assert(keys_vars.size() == keys.size());

  for (const var_t &key_var : keys_vars) {
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  if (hit) {
    const var_t hit_var = alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA);
    assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");
  } else {
    ingress_apply.indent();
    ingress_apply << table->id << ".apply();\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CacheTableLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const CacheTable *cache_table                  = get_tofino_ds<CacheTable>(ep, node->get_id());

  const Table *table = cache_table->get_table(node->get_node()->get_id());
  assert(table && "Table not found");

  const bool declared = declared_ds.contains(table->id);

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, keys, {node->get_value()}, false, keys_vars);
  assert(keys_vars.size() == keys.size());

  // The value in a container of its own. Overlaid with fields of other paths, bf-p4c 9.13.4 can
  // abort ("Compiler Bug: Metadata initialization analysis incorrect. Live ranges between ...
  // overlap"). The value is a variable of the control, which bf-p4c names with a
  // "_0" at the end.
  if (const std::optional<var_t> value_var = ingress_vars.get(node->get_value()); !declared && value_var) {
    code_template.get(MARKER_INGRESS_PRAGMAS) << "@pa_no_overlay(\"ingress\", \"" << value_var->name << "_0\")\n";
  }

  for (const var_t &key_var : keys_vars) {
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  const var_t hit_var = alloc_var("hit", node->get_hit().expr, FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CacheTablePut *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const CacheTable *cache_table                  = get_tofino_ds<CacheTable>(ep, node->get_id());
  const Digest &digest                           = cache_table->digest;

  // What the digest carries: the key as the table matches it, then the value. The fields are the
  // same for every put into this cache, and the deparser packs them once.
  std::vector<var_t> fields_vars;
  for (size_t i = 0; i < keys.size(); i++) {
    const code_t name = digest.id + "_key_" + std::to_string(keys[i]->getWidth()) + "b_" + std::to_string(i);
    fields_vars.push_back(alloc_var(name, keys[i]->getWidth(), SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA));
  }
  fields_vars.push_back(alloc_var(digest.id + "_value", node->get_value()->getWidth(), SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA));

  if (declared_ds.find(digest.id) == declared_ds.end()) {
    transpile_digest_decl(&digest);

    std::vector<code_t> fields;
    for (const var_t &field_var : fields_vars) {
      declare_var_in_ingress_metadata(field_var);
      fields.push_back(field_var.name);
    }
    transpile_digest(digest, fields);
  }

  for (size_t i = 0; i < keys.size(); i++) {
    ingress_apply.indent();
    ingress_apply << fields_vars[i].name << " = " << transpiler.transpile(keys[i]) << ";\n";
  }
  ingress_apply.indent();
  ingress_apply << fields_vars.back().name << " = " << transpiler.transpile(node->get_value()) << ";\n";
  ingress_apply.indent();
  ingress_apply << "ig_dprsr_md.digest_type = " << static_cast<int>(digest.digest_type) << ";\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::DecisionTreePredict *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DecisionTreeTables *tables                   = get_tofino_ds<DecisionTreeTables>(ep, node->get_id());
  const std::vector<klee::ref<klee::Expr>> &features = node->get_features();
  assert(features.size() == tables->features.size() && "One value per feature");

  const code_t value_name = tables->id + "_value";
  if (!decision_tree_sets.contains(tables->id)) {
    decision_tree_set_order.push_back(tables->id);
    decision_tree_sets[tables->id].tables = tables;

    const code_t value_type = Transpiler::type_from_size(DecisionTreeTables::VALUE_BITS);
    ingress.indent();
    ingress << value_type << " " << value_name << " = " << DecisionTreeTables::VALUE_BITS << "w0;\n";
  }

  decision_tree_site_t site{tables->id + "_load_" + std::to_string(ep_node->get_id()), tables->tree_index(node->get_obj()), {}, {}};
  for (size_t i = 0; i < tables->features.size(); i++) {
    const DecisionTreeTables::feature_t &feature = tables->features[i];
    if (!feature.table) {
      site.values.emplace_back();
      site.sources.emplace_back();
      continue;
    }

    // The feature is 32 bits to the NF; what its value takes of them is what the table matches.
    const code_t value = transpile_ordered_number(features[i]);
    const bool whole   = feature.value_bits == features[i]->getWidth();
    site.values.push_back(whole ? value : "(" + Transpiler::type_from_size(feature.value_bits) + ")(" + value + ")");

    klee::ref<klee::Expr> matched = features[i];
    while (matched->getKind() == klee::Expr::ZExt && matched->getKid(0)->getWidth() >= feature.value_bits) {
      matched = matched->getKid(0);
    }
    if (matched->getWidth() != feature.value_bits) {
      matched = solver_toolbox.exprBuilder->Extract(matched, 0, feature.value_bits);
    }
    const std::optional<var_t> source = ingress_vars.get(matched);
    site.sources.push_back(source && transpile_ordered_number(matched) == source->name ? source->name : "");
  }

  std::vector<code_t> statements{site.load_action + "();"};
  for (const DecisionTreeTables::feature_t &feature : tables->features) {
    if (feature.table) {
      statements.push_back(feature.table->id + ".apply();");
    }
  }
  statements.push_back(tables->tree_table.id + ".apply();");
  decision_tree_sets[tables->id].sites.push_back(std::move(site));

  if (const auto early = early_lookups.find(ep_node); early != early_lookups.end()) {
    add_early_lookup(early->second, statements);
  } else {
    for (const code_t &statement : statements) {
      ingress_apply.indent();
      ingress_apply << statement << "\n";
    }
  }

  alloc_var(value_name, node->get_prediction(), EXACT_NAME);

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::emit_decision_tree_tables() {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  // A set of tables holds several trees, and every prediction made with any of them goes through
  // it. A feature whose value no single field holds at every prediction is loaded into a field
  // shared by all the tables of the program (decision_tree_fields): each set uses as many low bits
  // of it as it needs.
  const auto low_bits = [](const code_t &field, bits_t bits, bits_t field_bits) {
    return bits == field_bits ? field : field + "[" + std::to_string(bits - 1) + ":0]";
  };

  if (decision_tree_set_order.empty()) {
    return;
  }

  const var_t tree_var = alloc_var("decision_tree_number", DecisionTreeTables::TREE_BITS, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(tree_var);

  for (const DS_ID &id : decision_tree_set_order) {
    const decision_tree_set_t &set   = decision_tree_sets.at(id);
    const DecisionTreeTables *tables = set.tables;

    std::vector<code_t> keys;
    std::vector<code_t> codes;
    std::vector<bool> loaded;
    for (size_t i = 0; i < tables->features.size(); i++) {
      const DecisionTreeTables::feature_t &feature = tables->features[i];
      const decision_tree_field_t &shared          = decision_tree_fields.at(i);

      if (!feature.table) {
        keys.emplace_back();
        codes.emplace_back();
        loaded.push_back(false);
        continue;
      }

      const code_t &source = set.sites.front().sources[i];
      const bool direct    = !source.empty() && std::all_of(set.sites.begin(), set.sites.end(),
                                                            [&](const decision_tree_site_t &site) { return site.sources[i] == source; });
      if (direct) {
        keys.push_back(source);
      } else {
        const var_t key_var =
            alloc_var("decision_tree_feature_" + std::to_string(i), shared.value_bits, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
        declare_var_in_ingress_metadata(key_var);
        keys.push_back(low_bits(key_var.name, feature.value_bits, shared.value_bits));
      }
      loaded.push_back(!direct);

      const var_t code_var =
          alloc_var("decision_tree_code_" + std::to_string(i), shared.code_bits, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(code_var);
      codes.push_back(low_bits(code_var.name, feature.code_bits, shared.code_bits));
    }

    // The tree and all the keys in one action: a statement of its own is a table of its own, and a
    // stage holds 16 tables.
    for (const decision_tree_site_t &site : set.sites) {
      std::vector<code_t> loads{tree_var.name + " = " + std::to_string(site.tree_index) + ";"};
      for (size_t i = 0; i < tables->features.size(); i++) {
        if (loaded[i]) {
          loads.push_back(keys[i] + " = " + site.values[i] + ";");
        }
      }
      transpile_action_decl(site.load_action, loads);
    }

    for (size_t i = 0; i < tables->features.size(); i++) {
      const DecisionTreeTables::feature_t &feature = tables->features[i];
      if (!feature.table) {
        continue;
      }

      const code_t action    = feature.table->id + "_set_code";
      const code_t code_type = Transpiler::type_from_size(feature.code_bits);

      ingress.indent();
      ingress << "action " << action << "(" << code_type << " code) { " << codes[i] << " = code; }\n";
      ingress.indent();
      ingress << "table " << feature.table->id << " {\n";
      ingress.inc();
      ingress.indent();
      ingress << "key = { " << tree_var.name << ": ternary; " << keys[i] << ": ternary; }\n";
      ingress.indent();
      ingress << "actions = { " << action << "; }\n";
      ingress.indent();
      ingress << "size = " << feature.table->capacity << ";\n";
      // The code field may hold another prediction's code, and a tree that does not test the
      // feature has no entries here. Bin 0 has no entries either: the controller leaves it to this
      // default, and installs the other bins as the fewest prefixes ORTC (Draves et al.,
      // "Constructing Optimal IP Routing Tables", INFOCOM 1999) finds, the longest one winning.
      ingress.indent();
      ingress << "default_action = " << action << "(0);\n";
      ingress.dec();
      ingress.indent();
      ingress << "}\n";
    }

    const code_t value_type = Transpiler::type_from_size(DecisionTreeTables::VALUE_BITS);
    ingress.indent();
    ingress << "action " << tables->tree_table.id << "_set_value(" << value_type << " value) { " << id << "_value = value; }\n";
    ingress.indent();
    ingress << "table " << tables->tree_table.id << " {\n";
    ingress.inc();
    ingress.indent();
    ingress << "key = {\n";
    ingress.inc();
    ingress.indent();
    ingress << tree_var.name << ": ternary;\n";
    for (const code_t &code : codes) {
      if (!code.empty()) {
        ingress.indent();
        ingress << code << ": ternary;\n";
      }
    }
    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    ingress.indent();
    ingress << "actions = { " << tables->tree_table.id << "_set_value; }\n";
    ingress.indent();
    ingress << "size = " << tables->tree_table.capacity << ";\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";
  }
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::MeterUpdate *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID meter_id                           = node->get_table_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> hit                = node->get_hit();
  const klee::ref<klee::Expr> pass               = node->get_pass();

  const Meter *meter = get_tofino_ds<Meter>(ep, meter_id);
  assert(meter && "Meter not found");

  const code_t meter_name  = meter_id + "_meter";
  const code_t action_name = meter_id + "_execute";
  const var_t color        = alloc_var(meter_id + "_color", METER_COLOR_WIDTH, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);

  std::vector<var_t> keys_vars;
  for (size_t i = 0; i < keys.size(); i++) {
    const code_t key_name = meter_id + "_key_" + std::to_string(keys[i]->getWidth()) + "b_" + std::to_string(i);
    const var_t key_var   = alloc_var(key_name, keys[i], SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    keys_vars.push_back(key_var);
    declare_var_in_ingress_metadata(key_var);
  }

  if (declared_ds.find(meter_id) == declared_ds.end()) {
    declared_ds.insert(meter_id);
    declare_var_in_ingress_metadata(color);

    ingress.indent();
    ingress << "DirectMeter(MeterType_t.BYTES) " << meter_name << ";\n";
    ingress << "\n";

    // The argument is named because a bare one is ambiguous between execute(MeterColor_t) and
    // execute(bit<32>), which bf-p4c rejects. It is the frame check sequence: an ingress byte
    // meter charges the frame including it, the NF's packet length excludes it.
    ingress.indent();
    ingress << "action " << action_name << "() {\n";
    ingress.inc();
    ingress.indent();
    ingress << color.name << " = " << meter_name << ".execute(adjust_byte_count = 32w" << METER_FCS_BYTES << ");\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    ingress << "\n";

    ingress.indent();
    ingress << "table " << meter_id << " {\n";
    ingress.inc();

    ingress.indent();
    ingress << "key = {\n";
    ingress.inc();
    for (const var_t &key_var : keys_vars) {
      ingress.indent();
      ingress << key_var.name << ": exact;\n";
    }
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.indent();
    ingress << "actions = {\n";
    ingress.inc();
    ingress.indent();
    ingress << action_name << ";\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.indent();
    ingress << "meters = " << meter_name << ";\n";

    // The bucket is born and dies with the entry, so the controller ages it out with the idle
    // timeout rather than freeing an index. A register on this table would be rejected: bf-p4c
    // refuses a table that carries both a meter and a register.
    ingress.indent();
    ingress << "idle_timeout = true;\n";

    ingress.indent();
    ingress << "size = " << meter->capacity << ";\n";

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    ingress << "\n";
  }

  for (const var_t &key_var : keys_vars) {
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  // A miss leaves the action unexecuted, so the colour must mean "in profile" beforehand: the BDD
  // only reads the verdict where the bucket was found.
  ingress_apply.indent();
  ingress_apply << color.name << " = " << METER_COLOR_GREEN << ";\n";

  const var_t hit_var = alloc_var("is_tracing", hit, FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, meter_id + ".apply().hit");

  // A DirectMeter has no index: the bucket IS the table entry. The symbol exists because
  // tb_is_tracing declares it, and a hand-off ships whatever the node declares, so it needs a
  // value even though nothing reads it -- the controller's insert takes only the bucket and key.
  const Call *tb_is_tracing = dynamic_cast<const Call *>(node->get_node());
  assert(tb_is_tracing && "Meter node is not a call");
  const klee::ref<klee::Expr> index = tb_is_tracing->get_call().args.at("index_out").out;
  const var_t index_var             = alloc_var("index", index);
  index_var.declare(ingress_apply, "0");

  const var_t pass_var = alloc_var("pass", pass, FORCE_BOOL);
  pass_var.declare(ingress_apply, color.name + " != " + std::to_string(METER_COLOR_RED));

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::MapSetTableLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID map_set_table_id                   = node->get_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const std::optional<symbol_t> hit              = node->get_hit();

  const MapSetTable *map_set_table = get_tofino_ds<MapSetTable>(ep, map_set_table_id);

  const bdd_node_id_t node_id = node->get_node()->get_id();
  const Table *table          = map_set_table->get_table(node_id);
  assert(table && "Table not found");

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, keys, {}, false, keys_vars);
  assert(keys_vars.size() == keys.size());

  for (const var_t &key_var : keys_vars) {
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  if (hit) {
    const var_t hit_var = alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA);
    assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");
  } else {
    ingress_apply.indent();
    ingress_apply << table->id << ".apply();\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::GuardedMapTableLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID id                                 = node->get_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> value              = node->get_value();
  const std::optional<symbol_t> hit              = node->get_hit();

  const GuardedMapTable *guarded_map_table = get_tofino_ds<GuardedMapTable>(ep, id);

  const bdd_node_id_t node_id = node->get_node()->get_id();
  const Table *table          = guarded_map_table->get_table(node_id);
  assert(table && "Table not found");

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, keys, {value}, false, keys_vars);
  assert(keys_vars.size() == keys.size());

  const Register &guard = guarded_map_table->guard;
  transpile_register_decl(&guard);

  for (const var_t &key_var : keys_vars) {
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  if (hit) {
    const var_t hit_var = alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA);
    assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");
  } else {
    ingress_apply.indent();
    ingress_apply << table->id << ".apply();\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::GuardedMapTableGuardCheck *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const bdd_node_id_t node_id                 = node->get_node()->get_id();
  const DS_ID id                              = node->get_id();
  const symbol_t &guard_allow                 = node->get_guard_allow();
  klee::ref<klee::Expr> guard_allow_condition = node->get_guard_allow_condition();

  const GuardedMapTable *guarded_map_table = get_tofino_ds<GuardedMapTable>(ep, id);
  const Register &guard                    = guarded_map_table->guard;

  assert(guard.actions.size() == 1);
  const RegisterActionType action_type      = *guard.actions.begin();
  const code_t guard_allow_read_action_name = build_register_action_name(&guard, action_type, ep_node);
  transpile_register_action_decl(&guard, guard_allow_read_action_name, action_type);

  const code_t guard_value    = id + "_guard_value_" + std::to_string(node_id);
  const var_t guard_value_var = alloc_var(guard_value, guard_allow.expr, SKIP_STACK_ALLOC);

  guard_value_var.declare(ingress, "0");

  coder_t guard_allow_check_body;
  guard_allow_check_body.indent();
  guard_allow_check_body << guard_value_var.name << " = " << guard_allow_read_action_name << ".execute(0);\n";
  const code_t guard_allow_check = id + "_guard_check_" + std::to_string(node_id);
  transpile_action_decl(guard_allow_check, guard_allow_check_body.split_lines());

  ingress_apply.indent();
  ingress_apply << guard_allow_check << "();\n";

  const code_t guard_allow_value = id + "_guard_allow";
  const var_t guard_allow_var    = alloc_var(guard_allow_value, guard_allow.expr, FORCE_BOOL | IS_INGRESS_METADATA);

  declare_var_in_ingress_metadata(guard_allow_var);

  ingress_apply.indent();
  ingress_apply << guard_allow_var.name << " = false;\n";

  ingress_apply.indent();
  ingress_apply << "if (" << guard_value_var.name << " != 0) {\n";

  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << guard_allow_var.name << " = true;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorTableLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID vector_table_id = node->get_id();
  klee::ref<klee::Expr> key   = node->get_key();
  klee::ref<klee::Expr> value = node->get_value();

  const VectorTable *vector_table = get_tofino_ds<VectorTable>(ep, vector_table_id);

  const bdd_node_id_t node_id = node->get_node()->get_id();
  const Table *table          = vector_table->get_table(node_id);
  assert(table && "Table not found");

  const code_t transpiled_key = transpiler.transpile(key);

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, {key}, {value}, true, keys_vars);

  assert(keys_vars.size() == 1);
  var_t key_var = keys_vars[0];

  ingress_apply.indent();
  ingress_apply << key_var.name << " = " << transpiled_key << ";\n";

  ingress_apply.indent();
  ingress_apply << table->id << ".apply();\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::DchainTableLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID dchain_table_id = node->get_id();
  klee::ref<klee::Expr> key   = node->get_key();
  std::optional<symbol_t> hit = node->get_hit();

  const DchainTable *dchain_table = get_tofino_ds<DchainTable>(ep, dchain_table_id);

  bdd_node_id_t node_id = node->get_node()->get_id();
  const Table *table    = dchain_table->get_table(node_id);
  assert(table && "Table not found");

  const code_t transpiled_key = transpiler.transpile(key);

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, {key}, {}, false, keys_vars);

  assert(keys_vars.size() == 1);
  var_t key_var = keys_vars[0];

  ingress_apply.indent();
  ingress_apply << key_var.name << " = " << transpiled_key << ";\n";

  if (hit) {
    var_t hit_var = alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA);
    assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");
  } else {
    ingress_apply.indent();
    ingress_apply << table->id << ".apply();\n";
  }

  return EPVisitor::Action::doChildren;
}

// A condition as a gateway can test it. A gateway does not shift, but comparing a value shifted
// right by a constant with a constant is comparing the value's upper bits with it.
code_t TofinoSynthesizer::transpile_gateway_condition(klee::ref<klee::Expr> condition) {
  const klee::Expr::Kind kind = condition->getKind();
  if (kind == klee::Expr::Eq || kind == klee::Expr::Ne) {
    for (unsigned side = 0; side < 2; side++) {
      klee::ref<klee::Expr> constant = condition->getKid(side);
      klee::ref<klee::Expr> shifted  = condition->getKid(1 - side);
      if (!is_constant(constant) || shifted->getKind() != klee::Expr::LShr || !is_constant(shifted->getKid(1))) {
        continue;
      }
      const bits_t width = shifted->getWidth();
      const u64 shift    = solver_toolbox.value_from_expr(shifted->getKid(1));
      const u64 value    = solver_toolbox.value_from_expr(constant);
      if (shift == 0 || shift >= width) {
        continue;
      }
      const code_t upper_bits = "(" + transpiler.transpile(shifted->getKid(0)) + ")[" + std::to_string(width - 1) + ":" + std::to_string(shift) + "]";
      return upper_bits + (kind == klee::Expr::Eq ? " == " : " != ") + Transpiler::transpile_literal(value, width - shift);
    }
  }
  return transpiler.transpile(condition);
}

// `field = code;`, where `code` computes `value`. The fine clock is bits of two fields side by
// side, cut at a bit that is no byte boundary: written by the ALU, the cut spreads to every field
// the result is then added to, subtracted from or copied into, and bf-p4c finds no containers for
// them ("PHV allocation was not successful"). The hash unit writes the field whole.
code_t TofinoSynthesizer::assignment_statement(const code_t &field, klee::ref<klee::Expr> value, const code_t &code) const {
  const code_t assignment = field + " = " + code + ";";
  return transpile_fine_clock(value) ? "@in_hash { " + assignment + " }" : assignment;
}

// A number a register action needs as a plain operand: a constant as it is, anything else in
// `field`, set ahead of the action. A comparison used as a number is 1 or 0.
code_t TofinoSynthesizer::materialize_number(klee::ref<klee::Expr> number, const var_t &field) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  if (is_constant(number)) {
    return Transpiler::transpile_literal(solver_toolbox.value_from_expr(number), number->getWidth());
  }

  // A comparison the NF widened, however it was then cut back to the cell's width.
  klee::ref<klee::Expr> condition = number;
  while (condition->getWidth() > 1) {
    // Sign-extending what is already wider than the comparison keeps its 0 or 1.
    const bool widened =
        condition->getKind() == klee::Expr::ZExt || (condition->getKind() == klee::Expr::SExt && condition->getKid(0)->getWidth() > 1);
    const bool low_bits = condition->getKind() == klee::Expr::Extract && llvm::dyn_cast<klee::ExtractExpr>(condition.get())->offset == 0;
    if (!widened && !low_bits) {
      break;
    }
    condition = condition->getKid(0);
  }

  if (condition->getWidth() == 1) {
    ingress_apply.indent();
    ingress_apply << "if (" << transpile_gateway_condition(condition) << ") {\n";
    ingress_apply.inc();
    ingress_apply.indent();
    ingress_apply << field.name << " = 1;\n";
    ingress_apply.dec();
    ingress_apply.indent();
    ingress_apply << "} else {\n";
    ingress_apply.inc();
    ingress_apply.indent();
    ingress_apply << field.name << " = 0;\n";
    ingress_apply.dec();
    ingress_apply.indent();
    ingress_apply << "}\n";
  } else {
    ingress_apply.indent();
    ingress_apply << assignment_statement(field.name, number, transpile_ordered_number(number)) << "\n";
  }

  return field.name;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterModify *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const klee::ref<klee::Expr> index     = node->get_index();
  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, node->get_id());
  assert(vector_register->regs.size() == 1 && "A modified cell is one register");
  const Register *reg = &vector_register->regs[0];

  transpile_register_decl(reg);
  ingress << "\n";

  const RegisterActionType action_type = VectorRegisterModify::action_of(node->get_kind());
  const code_t operand                 = materialize_number(node->get_operand(), register_operand_field(reg));

  // One action per kind of update for all the sites that make it; a constant operand is part of
  // the action, so each constant has its own.
  code_t action_name = build_register_action_name(reg, action_type);
  if (is_constant(node->get_operand())) {
    action_name += "_" + std::to_string(solver_toolbox.value_from_expr(node->get_operand()));
  }

  if (declared_ds.insert(action_name).second) {
    transpile_register_action_decl(reg, action_name, action_type,
                                   register_action_extras_t{
                                       .external_var             = operand,
                                       .extra_constant           = {},
                                       .extra_condition          = {},
                                       .write_value              = {},
                                       .temporary_transpilations = {},
                                   });
  }

  // What the action hands back: the cell as the borrow read it, or, for a min/max, the new cell,
  // which is the low bits of the result of the call the NF made.
  const bool returns_new_cell             = !node->get_absorbed_result().isNull();
  const klee::ref<klee::Expr> absorbed    = node->get_absorbed_result();
  const klee::ref<klee::Expr> handed_back = returns_new_cell ? klee::ExtractExpr::create(absorbed, 0, reg->value_size) : node->get_cell();

  const var_t out_var = alloc_var("vector_reg_value", handed_back, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(out_var);

  ingress << "\n";
  emit_register_execute(out_var.name, action_name, index, transpile_number(index), ep_node, {}, true);

  // An addition hands back the cell as it was. Where the NF goes on to use the sum, it is computed
  // from that, in a field of its own.
  const Call *vector_return = dynamic_cast<const Call *>(node->get_node());
  if (node->get_kind() == RegisterModificationKind::Add && vector_return->is_written_vector_value_read_after_return()) {
    const var_t sum_var = alloc_var("reg_sum", vector_return->get_call().args.at("value").in, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(sum_var);
    // In an action of its own: written inline, bf-p4c substitutes the addition for the field
    // wherever the field is read, and a header rewrite cannot take an addition as its source.
    const code_t sum_action = action_name + "_sum";
    transpile_action_decl(sum_action, {sum_var.name + " = " + out_var.name + " + " + operand + ";"});
    ingress_apply.indent();
    ingress_apply << sum_action << "();\n";
  }

  // The NF holds the result of its min/max call at the call's own width.
  if (returns_new_cell && absorbed->getWidth() > reg->value_size) {
    const var_t result_var = alloc_var("reg_result", absorbed, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(result_var);
    ingress_apply.indent();
    ingress_apply << result_var.name << " = (" << Transpiler::type_from_size(absorbed->getWidth()) << ")(" << out_var.name << ");\n";
  }

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::emit_compared_register(const EP *ep, const EPNode *ep_node, DS_ID id, klee::ref<klee::Expr> index,
                                               klee::ref<klee::Expr> value, const Tofino::VectorRegisterLookup::compared_t &compared,
                                               bool stores_time) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, id);
  assert_or_panic(vector_register->regs.size() == 1, "A compared cell is one register");
  const Register *reg = &vector_register->regs[0];

  const var_t operand    = register_operand_field(reg);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);
  ingress_apply.indent();
  ingress_apply << assignment_statement(operand.name, compared.time, transpiler.transpile(compared.time)) << "\n";

  const code_t action_name = reg->id + "_age_below_" + std::to_string(compared.bound) + (stores_time ? "_and_store" : "");
  if (declared_ds.insert(action_name).second) {
    const code_t value_type = Transpiler::type_from_size(reg->value_size);
    ingress.indent();
    ingress << "RegisterAction2<" << value_type << ", bit<32>, bit<8>, " << value_type << ">(" << reg->id << ") " << action_name << " = {\n";
    ingress.inc();
    ingress.indent();
    ingress << "void apply(inout " << value_type << " value, out bit<8> out_value, out " << value_type << " cell) {\n";
    ingress.inc();
    ingress.indent();
    ingress << "cell = value;\n";
    ingress.indent();
    ingress << "if (" << operand.name << " - value < " << Transpiler::transpile_literal(compared.bound, reg->value_size) << ") {\n";
    ingress.inc();
    ingress.indent();
    ingress << "out_value = 1;\n";
    ingress.dec();
    ingress.indent();
    ingress << "} else {\n";
    ingress.inc();
    ingress.indent();
    ingress << "out_value = 0;\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    if (stores_time) {
      ingress.indent();
      ingress << "value = " << operand.name << ";\n";
    }
    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    ingress.dec();
    ingress.indent();
    ingress << "};\n";
  }

  const var_t flag_var = alloc_var("vector_reg_value", compared.flag, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(flag_var);
  const var_t cell_var = alloc_var("vector_reg_value", value, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(cell_var);
  ingress << "\n";
  emit_register_execute(flag_var.name, action_name, index, transpile_number(index), ep_node, {cell_var.name}, true);
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterTestAndUpdate *node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, node->get_id());
  for (const Register &reg : vector_register->regs) {
    transpile_register_decl(&reg);
  }
  ingress << "\n";

  emit_compared_register(ep, ep_node, node->get_id(), node->get_index(), node->get_value(), node->get_compared(), true);
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterLookup *node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const DS_ID id              = node->get_id();
  klee::ref<klee::Expr> index = node->get_index();
  klee::ref<klee::Expr> value = node->get_value();

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, id);

  std::vector<const Register *> regs;
  for (const Register &reg : vector_register->regs) {
    regs.push_back(&reg);
  }

  std::sort(regs.begin(), regs.end(), [](const Register *r0, const Register *r1) { return natural_compare(r0->id, r1->id); });

  for (const Register *reg : regs) {
    transpile_register_decl(reg);
  }

  if (!regs.empty()) {
    ingress << "\n";
  }

  // A cell only compared: the stateful ALU compares it and hands back a flag
  // (tofino/experiments/salu-compare). The cell comes back too, as a second value: a path the
  // controller takes on from reads it.
  if (const std::optional<Tofino::VectorRegisterLookup::compared_t> &compared = node->get_compared()) {
    emit_compared_register(ep, ep_node, id, index, value, *compared, false);
    return EPVisitor::Action::doChildren;
  }

  const bool shares_actions = vector_registers_sharing_actions.contains(id);

  int i         = 0;
  bits_t offset = 0;
  for (const Register *reg : regs) {
    const code_t action_name = build_register_action_name(reg, RegisterActionType::Read, shares_actions ? nullptr : ep_node);
    if (!shares_actions || declared_ds.insert(action_name).second) {
      transpile_register_action_decl(reg, action_name, RegisterActionType::Read);
    }

    const klee::ref<klee::Expr> entry_expr = solver_toolbox.exprBuilder->Extract(value, offset, reg->value_size);

    // Bind the read value to ingress metadata rather than an apply-local: the value
    // may be consumed on a different branch than the read (e.g. a count read once and
    // tested in gateways on multiple paths), and a local would be out of scope there.
    const std::string value_prefix_name = "vector_reg_value";
    const var_t value_var               = alloc_var(value_prefix_name, entry_expr, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(value_var);

    ingress << "\n";
    emit_register_execute(value_var.name, action_name, index, transpile_number(index), ep_node, {}, shares_actions);

    offset += reg->value_size;
    i++;
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterUpdate *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID id                          = node->get_id();
  const klee::ref<klee::Expr> index       = node->get_index();
  const klee::ref<klee::Expr> value       = node->get_read_value();
  const klee::ref<klee::Expr> write_value = node->get_write_value();

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, id);

  std::vector<const Register *> regs;
  for (const Register &reg : vector_register->regs) {
    regs.push_back(&reg);
  }

  std::sort(regs.begin(), regs.end(), [](const Register *r0, const Register *r1) { return natural_compare(r0->id, r1->id); });

  for (const Register *reg : regs) {
    transpile_register_decl(reg);
  }

  if (!regs.empty()) {
    ingress << "\n";
  }

  // `*reg += delta` (increment by an expression that doesn't read the register's
  // own value): materialize the delta in a regular action, then let the stateful
  // ALU add it. Bind the register's new value so downstream nodes can use it.
  std::optional<klee::ref<klee::Expr>> increment_delta = LibCore::get_increment_delta(value, write_value);
  if (increment_delta.has_value() && regs.size() == 1) {
    const Register *reg = regs[0];

    // A register's stateful ALU has one PHV input, so every table executing the register reads
    // the increment of every other, and an increment written on a path after another path's
    // execution has no stage to go to (counters bumped on the data path and
    // again on the DNS path). A constant goes into the action itself, and a value the parser
    // already holds is read where it is; only a computed increment needs a field of its own.
    const code_t delta_code = transpiler.transpile(*increment_delta);
    code_t increment;
    if (is_constant(*increment_delta)) {
      increment = delta_code;
    } else if (const std::optional<var_t> held = ingress_vars.get(*increment_delta); held && held->name == delta_code && !held->is_header_field) {
      increment = held->name;
    } else {
      const var_t delta_var = alloc_var("reg_incr", *increment_delta, IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(delta_var);
      ingress_apply.indent();
      ingress_apply << delta_var.name << " = " << delta_code << ";\n";
      increment = delta_var.name;
    }

    const code_t action_name = build_register_action_name(reg, RegisterActionType::AddValue, ep_node);

    // An index computed inline (a counter per masked address: `addr & 0xff`) is "too complex"
    // for the register's primitive: it goes through a field of the register's addressing width,
    // executed from its own action. A constant or a field is executed as it is.
    code_t index_code = transpile_number(index);
    std::optional<bits_t> index_bits;
    const bool index_is_name = std::regex_match(index_code, std::regex("[A-Za-z_][A-Za-z0-9_.]*"));
    if (!is_constant(index) && !index_is_name) {
      index_bits                  = register_index_bits(reg->capacity);
      const code_t index_type_str = TofinoSynthesizer::Transpiler::type_from_size(*index_bits);
      const var_t index_var       = alloc_var("reg_incr_index", *index_bits, IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(index_var);
      ingress_apply.indent();
      ingress_apply << index_var.name << " = (" << index_type_str << ")(" << index_code << ");\n";
      index_code = index_var.name;
    }

    transpile_register_action_decl(reg, action_name, RegisterActionType::AddValue,
                                   register_action_extras_t{
                                       .external_var             = increment,
                                       .extra_constant           = {},
                                       .extra_condition          = {},
                                       .write_value              = {},
                                       .temporary_transpilations = {},
                                   },
                                   index_bits);

    // A field another register's execution computed the index into (see emit_register_execute):
    // executed straight from the apply block, "the index is too complex for the primitive".
    const bool index_computed_for_execute = index_is_name && index_code.find("regexec_") != code_t::npos;

    if (index_bits || index_computed_for_execute) {
      // Executed from its own action (see emit_register_execute): fused with a neighbouring
      // statement, the hash-addressed table would carry action data, which it cannot.
      const var_t new_value_var = alloc_var("reg_new", write_value, IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(new_value_var);
      emit_register_execute(new_value_var.name, action_name, index, index_code, ep_node);
      return EPVisitor::Action::doChildren;
    }

    const var_t new_value_var = alloc_var("reg_new", write_value);
    new_value_var.declare(ingress_apply, action_name + ".execute(" + index_code + ")");

    return EPVisitor::Action::doChildren;
  }

  bits_t offset = 0;
  for (const Register *reg : regs) {
    const klee::ref<klee::Expr> reg_write_expr = solver_toolbox.exprBuilder->Extract(write_value, offset, reg->value_size);

    if (vector_registers_sharing_actions.contains(id)) {
      // One write action for all the sites, writing the register's one operand field. A constant
      // is part of the action instead, so each constant has its own: setting the field would be
      // one more table, and a stage holds 16.
      code_t action_name = build_register_action_name(reg, RegisterActionType::Write);
      code_t written;
      if (is_constant(reg_write_expr)) {
        const u64 constant = solver_toolbox.value_from_expr(reg_write_expr);
        action_name += "_" + std::to_string(constant);
        written = Transpiler::transpile_literal(constant, reg->value_size);
      } else {
        const var_t operand = register_operand_field(reg);
        ingress_apply.indent();
        ingress_apply << assignment_statement(operand.name, reg_write_expr, transpiler.transpile(reg_write_expr)) << "\n";
        written = operand.name;
      }

      if (declared_ds.insert(action_name).second) {
        transpile_register_action_decl(reg, action_name, RegisterActionType::Write,
                                       register_action_extras_t{
                                           .external_var             = written,
                                           .extra_constant           = {},
                                           .extra_condition          = {},
                                           .write_value              = {},
                                           .temporary_transpilations = {},
                                       });
      }
      emit_register_execute("", action_name, index, transpile_number(index), ep_node, {}, true);

      offset += reg->value_size;
      continue;
    }

    std::optional<var_t> reg_write_var = ingress_vars.get(reg_write_expr);

    if (!reg_write_var) {
      const code_t write_expr       = transpiler.transpile(reg_write_expr);
      const var_t new_reg_write_var = alloc_var("reg_write", reg_write_expr, IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(new_reg_write_var);

      ingress_apply.indent();
      ingress_apply << new_reg_write_var.name << " = " << write_expr << ";\n";

      reg_write_var = new_reg_write_var;
    }

    const code_t action_name = build_register_action_name(reg, RegisterActionType::Write, ep_node);
    transpile_register_action_decl(reg, action_name, RegisterActionType::Write,
                                   register_action_extras_t{
                                       .external_var             = reg_write_var->name,
                                       .extra_constant           = {},
                                       .extra_condition          = {},
                                       .write_value              = {},
                                       .temporary_transpilations = {},
                                   });

    emit_register_execute("", action_name, index, transpile_number(index), ep_node);

    offset += reg->value_size;
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterSplitReadWrite *node) {
  // Actually nothing to do here, this module creates other modules.
  panic("VectorRegisterSplitReadWrite should not be visited directly");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterReadConditionalUpdateSingleAction *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID id                    = node->get_id();
  klee::ref<klee::Expr> index       = node->get_index();
  klee::ref<klee::Expr> value       = node->get_read_value();
  klee::ref<klee::Expr> write_value = node->get_write_value();
  klee::ref<klee::Expr> condition   = node->get_condition();

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, id);

  std::vector<const Register *> regs;
  for (const Register &reg : vector_register->regs) {
    regs.push_back(&reg);
  }

  std::sort(regs.begin(), regs.end(), [](const Register *r0, const Register *r1) { return natural_compare(r0->id, r1->id); });

  // Max-swap that returns the displaced value (the shadow): keep the larger in the
  // register, return min(value, write). The register action does the compare and
  // conditional write internally, so there's no separate branch (already collapsed).
  if (node->get_returns_shadow()) {
    const Register *reg = regs.front();
    transpile_register_decl(reg);
    ingress << "\n";

    const klee::ref<klee::Expr> keep_larger = solver_toolbox.exprBuilder->Ult(value, write_value);
    const code_t action_name                = build_register_action_name(reg, RegisterActionType::ReadConditionalWriteReturnOther, ep_node);
    transpile_register_action_decl(reg, action_name, RegisterActionType::ReadConditionalWriteReturnOther,
                                   register_action_extras_t{
                                       .external_var             = {},
                                       .extra_constant           = {},
                                       .extra_condition          = keep_larger,
                                       .write_value              = write_value,
                                       .temporary_transpilations = {{value, "value"}},
                                   });

    // The register returns min(value, write) = the shadow. The NF exposes that shadow
    // as the return symbol of a min() call (which process_node consumed), so bind the
    // register output to that symbol; downstream uses then resolve to this register.
    klee::ref<klee::Expr> shadow_expr = node->get_shadow_symbol();
    if (shadow_expr.isNull()) {
      shadow_expr = solver_toolbox.exprBuilder->Select(solver_toolbox.exprBuilder->Ult(value, write_value), value, write_value);
    }
    // Bind the shadow to an ingress-metadata field (not an apply-local): downstream
    // consumers can be later register actions whose apply() bodies may reference
    // `meta.*` but not a control-apply local, and metadata sidesteps use-before-decl.
    const var_t shadow_var = alloc_var("vector_reg_shadow", shadow_expr, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(shadow_var);

    // A register .execute() needs a simple index field of exactly the register's
    // addressing width, not an inline expression (e.g. `hash >> 26`) nor a wider field.
    // Materialize the index into a narrow ingress-metadata field, truncating to width.
    const bits_t index_bits     = register_index_bits(reg->capacity);
    const code_t index_type_str = TofinoSynthesizer::Transpiler::type_from_size(index_bits);
    const code_t index_code     = transpile_number(index);
    const var_t index_var       = alloc_var("vector_reg_index", index_bits, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(index_var);
    ingress_apply.indent();
    ingress_apply << index_var.name << " = (" << index_type_str << ")(" << index_code << ");\n";

    emit_register_execute(shadow_var.name, action_name, index, index_var.name, ep_node);

    return EPVisitor::Action::doChildren;
  }

  bits_t offset = 0;
  std::vector<var_t> value_vars;
  for (const Register *reg : regs) {
    const klee::ref<klee::Expr> entry_expr = solver_toolbox.exprBuilder->Extract(value, offset, reg->value_size);
    const std::string value_prefix_name    = "vector_reg_value";
    const var_t value_var                  = alloc_var(value_prefix_name, entry_expr);
    value_vars.push_back(value_var);
    offset += reg->value_size;
  }

  for (const Register *reg : regs) {
    transpile_register_decl(reg);
  }

  if (!regs.empty()) {
    ingress << "\n";
  }

  int i = 0;
  for (const Register *reg : regs) {
    const code_t action_name = build_register_action_name(reg, RegisterActionType::ReadConditionalWrite, ep_node);
    transpile_register_action_decl(reg, action_name, RegisterActionType::ReadConditionalWrite,
                                   register_action_extras_t{
                                       .external_var             = {},
                                       .extra_constant           = {},
                                       .extra_condition          = condition,
                                       .write_value              = write_value,
                                       .temporary_transpilations = {{value, "value"}},
                                   });

    const code_t assignment = action_name + ".execute(" + transpiler.transpile(index) + ")";
    const var_t value_var   = value_vars[i];

    ingress << "\n";
    value_var.declare(ingress_apply, assignment);

    i++;
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterReadConditionalIncrement *node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const DS_ID id                    = node->get_id();
  klee::ref<klee::Expr> index       = node->get_index();
  klee::ref<klee::Expr> value       = node->get_read_value();
  klee::ref<klee::Expr> write_value = node->get_write_value();
  klee::ref<klee::Expr> condition   = node->get_condition();

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, id);

  std::vector<const Register *> regs;
  for (const Register &reg : vector_register->regs) {
    regs.push_back(&reg);
  }
  assert(regs.size() == 1 && "conditional-increment counter must be a single-field register");
  const Register *reg = regs.front();

  transpile_register_decl(reg);
  ingress << "\n";

  // Single register action: return the OLD value, then conditionally increment it.
  //   apply(inout value, out out_value) { out_value = value; if (cond) value = value + delta; }
  const code_t action_name = build_register_action_name(reg, RegisterActionType::ReadConditionalWrite, ep_node);
  transpile_register_action_decl(reg, action_name, RegisterActionType::ReadConditionalWrite,
                                 register_action_extras_t{
                                     .external_var             = {},
                                     .extra_constant           = {},
                                     .extra_condition          = condition,
                                     .write_value              = write_value,
                                     .temporary_transpilations = {{value, "value"}},
                                 });

  // Bind the returned OLD value to ingress metadata so both branch continuations can
  // use it (post-op count is `old` on the no-increment side, `old + delta` on the other).
  const var_t value_var = alloc_var("vector_reg_value", value, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(value_var);

  emit_register_execute(value_var.name, action_name, index, transpile_number(index), ep_node);

  return EPVisitor::Action::doChildren;
}

// One action on a paired register entry: two tests, one per field, both handed back in the
// action's one predicate output (one-hot over the two: 1 neither, 2 the first only, 4 the second
// only, 8 both) and decoded into a flag each by a table; the entry written whole on one outcome
// of their conjunction or disjunction (tofino/experiments/paired-owner-time).
void TofinoSynthesizer::emit_paired_conditional_update(const EPNode *ep_node, const Register *reg, klee::ref<klee::Expr> index,
                                                       klee::ref<klee::Expr> value, klee::ref<klee::Expr> condition,
                                                       const Tofino::VectorRegisterConditionalUpdate::pair_t &pair) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const code_t field_type = Transpiler::type_from_size(reg->value_size);
  const code_t pair_type  = register_pair_type(reg);

  std::map<klee::ref<klee::Expr>, code_t> names;
  for (size_t i = 0; i < pair.operands.size(); i++) {
    // A value held whole in a field of its own is read where it is.
    code_t held = transpiler.transpile(pair.operands[i]);
    for (const auto &[apply_local, source] : control_scope_source) {
      held = std::regex_replace(held, std::regex("\\b" + apply_local + "\\b"), source);
    }
    if (std::regex_match(held, std::regex("[A-Za-z_][A-Za-z0-9_.]*"))) {
      names[pair.operands[i]] = held;
      continue;
    }

    const var_t operand = alloc_var(reg->id + "_operand_" + std::to_string(i), reg->value_size, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    if (declared_ds.insert(operand.name).second) {
      declare_var_in_ingress_metadata(operand);
    }
    // Next to a second input the register's input crossbar does not take a value copied from an
    // unaligned slice (the clock's): an identity hash hands every input over realigned.
    code_t input = transpiler.transpile(pair.operands[i]);
    for (const auto &[apply_local, source] : control_scope_source) {
      input = std::regex_replace(input, std::regex("\\b" + apply_local + "\\b"), source);
    }
    const code_t setter = operand.name.substr(operand.name.rfind('.') + 1) + "_set";
    if (declared_ds.insert(setter).second) {
      ingress.indent();
      ingress << "Hash<" << field_type << ">(HashAlgorithm_t.IDENTITY) " << setter << "_hash;\n";
      ingress.indent();
      ingress << "action " << setter << "() {\n";
      ingress.inc();
      ingress.indent();
      ingress << operand.name << " = " << setter << "_hash.get({ " << input << " });\n";
      ingress.dec();
      ingress.indent();
      ingress << "}\n\n";
    }
    ingress_apply.indent();
    ingress_apply << setter << "();\n";
    names[pair.operands[i]] = operand.name;
  }

  const code_t action_name = build_register_action_name(reg, RegisterActionType::ReadConditionalWrite, ep_node);

  ingress.indent();
  // With the entry handed back too, the predicate is the last output: as the first, the model aborts
  // on the first packet (tofino/experiments/predicate-output-position).
  if (pair.cell_read_beyond_tests) {
    ingress << "RegisterAction3<" << pair_type << ", bit<32>, " << field_type << ", " << field_type << ", bit<4>>(" << reg->id << ") " << action_name
            << " = {\n";
  } else {
    ingress << "RegisterAction<" << pair_type << ", bit<32>, bit<4>>(" << reg->id << ") " << action_name << " = {\n";
  }
  ingress.inc();
  ingress.indent();
  ingress << "void apply(inout " << pair_type << " value, ";
  if (pair.cell_read_beyond_tests) {
    ingress << "out " << field_type << " lo, out " << field_type << " hi, ";
  }
  ingress << "out bit<4> tests) {\n";
  ingress.inc();
  for (size_t i = 0; i < pair.tests.size(); i++) {
    std::map<klee::ref<klee::Expr>, code_t> test_names = names;
    test_names[pair.tests[i].field]                    = pair.tests[i].high ? "value.hi" : "value.lo";
    ingress.indent();
    ingress << "bool test_" << i << " = " << transpiler.transpile(pair.tests[i].expr, TRANSPILER_OPT_NO_OPTION, test_names) << ";\n";
  }
  ingress.indent();
  ingress << "tests = this.predicate" << (pair.cell_read_beyond_tests ? "<bit<4>>" : "") << "(test_0, test_1);\n";
  if (pair.cell_read_beyond_tests) {
    ingress.indent();
    ingress << "lo = value.lo;\n";
    ingress.indent();
    ingress << "hi = value.hi;\n";
  }

  const bool conjunction = condition->getKind() == klee::Expr::And;
  ingress.indent();
  if (pair.written_if_condition_holds) {
    ingress << "if (test_0 " << (conjunction ? "&&" : "||") << " test_1) {\n";
  } else {
    ingress << "if (!test_0 " << (conjunction ? "||" : "&&") << " !test_1) {\n";
  }
  ingress.inc();
  for (size_t field = 0; field < pair.written.size(); field++) {
    klee::ref<klee::Expr> written = pair.written[field];
    ingress.indent();
    ingress << "value." << (field == 0 ? "lo" : "hi") << " = "
            << (is_constant(written) ? Transpiler::transpile_literal(solver_toolbox.value_from_expr(written), reg->value_size) : names.at(written))
            << ";\n";
  }
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.dec();
  ingress.indent();
  ingress << "};\n\n";

  const var_t tests_var = alloc_var(action_name + "_tests", 4, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(tests_var);

  std::vector<code_t> entry_outs;
  if (pair.cell_read_beyond_tests) {
    for (bits_t offset = 0; offset < 2 * reg->value_size; offset += reg->value_size) {
      const var_t field_var = alloc_var("vector_reg_value", solver_toolbox.exprBuilder->Extract(value, offset, reg->value_size), IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(field_var);
      entry_outs.push_back(field_var.name);
    }
  }

  std::vector<code_t> flags;
  for (const Tofino::VectorRegisterConditionalUpdate::pair_t::test_t &test : pair.tests) {
    const var_t flag_var = alloc_var("vector_reg_value", test.flag, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(flag_var);
    flags.push_back(flag_var.name);
  }

  const code_t decode = action_name + "_decode";
  ingress.indent();
  ingress << "action " << decode << "_set(bit<8> test_0, bit<8> test_1) {\n";
  ingress.inc();
  ingress.indent();
  ingress << flags[0] << " = test_0;\n";
  ingress.indent();
  ingress << flags[1] << " = test_1;\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.indent();
  ingress << "table " << decode << " {\n";
  ingress.inc();
  ingress.indent();
  ingress << "key = { " << tests_var.name << ": exact; }\n";
  ingress.indent();
  ingress << "actions = { " << decode << "_set; }\n";
  ingress.indent();
  ingress << "const entries = { 1: " << decode << "_set(0, 0); 2: " << decode << "_set(1, 0); 4: " << decode << "_set(0, 1); 8: " << decode
          << "_set(1, 1); }\n";
  ingress.indent();
  ingress << "const default_action = " << decode << "_set(0, 0);\n";
  ingress.indent();
  ingress << "size = 4;\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";

  if (entry_outs.empty()) {
    emit_register_execute(tests_var.name, action_name, index, transpile_number(index), ep_node);
  } else {
    emit_register_execute(entry_outs[0], action_name, index, transpile_number(index), ep_node, {entry_outs[1], tests_var.name});
  }

  ingress_apply.indent();
  ingress_apply << decode << ".apply();\n";
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorRegisterConditionalUpdate *node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const DS_ID id              = node->get_id();
  klee::ref<klee::Expr> index = node->get_index();
  klee::ref<klee::Expr> value = node->get_read_value();

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, id);
  assert(vector_register->regs.size() == 1 && "a cell updated conditionally in one action is a single register");
  const Register *reg = &vector_register->regs.front();

  transpile_register_decl(reg);
  ingress << "\n";

  if (const std::optional<Tofino::VectorRegisterConditionalUpdate::pair_t> &pair = node->get_pair()) {
    emit_paired_conditional_update(ep_node, reg, index, value, node->get_condition(), *pair);
    return EPVisitor::Action::doChildren;
  }

  // The two tests are boolean terms to P4, which joins them with && and ||, not the & and | of
  // the expression they come from.
  const std::map<klee::ref<klee::Expr>, code_t> cell_as_value{{value, "value"}};
  klee::ref<klee::Expr> condition = node->get_condition();
  code_t condition_code;
  if (condition->getKind() == klee::Expr::And || condition->getKind() == klee::Expr::Or) {
    condition_code = "(" + transpiler.transpile(condition->getKid(0), TRANSPILER_OPT_NO_OPTION, cell_as_value) + ")" +
                     (condition->getKind() == klee::Expr::And ? " && " : " || ") + "(" +
                     transpiler.transpile(condition->getKid(1), TRANSPILER_OPT_NO_OPTION, cell_as_value) + ")";
  } else {
    condition_code = transpiler.transpile(condition, TRANSPILER_OPT_NO_OPTION, cell_as_value);
  }

  const code_t action_name = build_register_action_name(reg, RegisterActionType::ReadConditionalWrite, ep_node);
  transpile_register_action_decl(reg, action_name, RegisterActionType::ReadConditionalWrite,
                                 register_action_extras_t{
                                     .external_var             = {},
                                     .extra_constant           = {},
                                     .extra_condition          = condition,
                                     .write_value              = node->get_write_on_true(),
                                     .else_write_value         = node->get_write_on_false(),
                                     .extra_condition_code     = condition_code,
                                     .temporary_transpilations = cell_as_value,
                                 });

  // The cell as it was, for the branch that follows and for whatever either side does with it.
  const var_t value_var = alloc_var("vector_reg_value", value, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(value_var);

  emit_register_execute(value_var.name, action_name, index, transpile_number(index), ep_node);

  return EPVisitor::Action::doChildren;
}

namespace {

using Tofino::DnsGetResponse;

// The headers the parser takes a DNS response's question and records into, in wire order: a label
// is its length byte and one header per piece (DnsGetResponse::SLOT_CHUNKS).
code_t dns_label_hdr(u32 slot) { return "hdr.dns_l" + std::to_string(slot); }
code_t dns_chunk_hdr(u32 slot, const DnsGetResponse::slot_chunk_t &chunk) { return dns_label_hdr(slot) + "_" + chunk.suffix; }
const code_t DNS_NAME_FIELD_PREFIX = "dns_name_l";

code_t dns_name_field(u32 slot, const code_t &suffix) { return DNS_NAME_FIELD_PREFIX + std::to_string(slot) + "_" + suffix; }

constexpr const char *DNS_LABELS_VAR         = "meta.dns_labels";
constexpr const char *DNS_RESPONSE_FOUND_VAR = "meta.dns_response_found";
constexpr const char *DNS_ADDRESS_VAR        = "meta.dns_address";

// The CNAME walk: the record's RDATA length goes in the parser counter and the parser
// advances a byte per step; over 50 bytes it takes 50 in one step first.
constexpr const u32 DNS_CNAME_CUT = 50;

} // namespace

void TofinoSynthesizer::transpile_dns_response_decls() {
  if (dns_response_declared) {
    return;
  }
  dns_response_declared = true;

  coder_t &custom_hdrs  = get(MARKER_CUSTOM_HEADERS);
  coder_t &ingress_hdrs = get(MARKER_INGRESS_HEADERS);
  coder_t &parser_decl  = get(MARKER_INGRESS_PARSER_DECLARATIONS);

  custom_hdrs << "header dns_label_h {\n  bit<8> len;\n}\n";
  for (const DnsGetResponse::slot_chunk_t &chunk : DnsGetResponse::SLOT_CHUNKS) {
    custom_hdrs << "header dns_" << chunk.suffix << "_h {\n  bit<" << chunk.size * 8 << "> v;\n}\n";
  }
  custom_hdrs << "header dns_query_tc_h {\n  bit<16> qtype;\n  bit<16> qclass;\n}\n";
  custom_hdrs << "header dns_answer_h {\n  bit<16> name;\n  bit<16> rr_type;\n  bit<16> rr_class;\n  bit<32> ttl;\n  bit<8> rd_length_hi;\n  bit<8> "
                 "rd_length_lo;\n}\n";
  custom_hdrs << "header dns_a_ip_h {\n  bit<32> address;\n}\n";

  auto declare_hdr = [&ingress_hdrs](const code_t &type, const code_t &name) {
    ingress_hdrs.indent();
    ingress_hdrs << type << " " << name.substr(4) << ";\n";
  };

  for (u32 slot = 0; slot < DnsGetResponse::MAX_LABELS; slot++) {
    declare_hdr("dns_label_h", dns_label_hdr(slot));
    for (const DnsGetResponse::slot_chunk_t &chunk : DnsGetResponse::SLOT_CHUNKS) {
      declare_hdr(code_t("dns_") + chunk.suffix + "_h", dns_chunk_hdr(slot, chunk));
    }
  }
  declare_hdr("dns_label_h", dns_label_hdr(DnsGetResponse::MAX_LABELS)); // The name's terminator after a full name.
  declare_hdr("dns_query_tc_h", "hdr.dns_query_tc");
  declare_hdr("dns_answer_h", "hdr.dns_cname");
  declare_hdr("dns_answer_h", "hdr.dns_answer");
  declare_hdr("dns_a_ip_h", "hdr.dns_a_ip");

  // A packet with a CNAME and an A record has both headers extracted. bf-p4c shares containers
  // between their fields, and a Tofino 1 parser rejects a packet that writes a container twice.
  for (const char *field : {"name", "rr_type", "rr_class", "ttl", "rd_length_hi", "rd_length_lo"}) {
    code_template.get(MARKER_INGRESS_PRAGMAS) << "@pa_no_overlay(\"ingress\", \"hdr.dns_cname." << field << "\")\n";
  }

  parser_decl.indent();
  parser_decl << "ParserCounter() dns_counter;\n";
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::DnsGetResponse *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const std::vector<klee::ref<klee::Expr>> fields = DnsGetResponse::name_fields(node->get_dns_name());

  const bool declare = !dns_response_declared;
  transpile_dns_response_decls();

  // The count and whether an address was found are the parser's. The address is the A record's,
  // copied out of it: a punted response reaches the controller without the records the parser
  // stepped over, so the address travels with the packet (SendToController), as the packet's bytes.
  const var_t labels_var  = alloc_var(DNS_LABELS_VAR, fields[0], EXACT_NAME);
  const var_t found_var   = alloc_var(DNS_RESPONSE_FOUND_VAR, node->get_found(), EXACT_NAME);
  const var_t address_var = alloc_var(DNS_ADDRESS_VAR, node->get_address(), EXACT_NAME);

  if (declare) {
    declare_var_in_ingress_metadata(labels_var);
    declare_var_in_ingress_metadata(found_var);
    declare_var_in_ingress_metadata(address_var);
  }

  ingress_apply.indent();
  ingress_apply << DNS_ADDRESS_VAR << " = hdr.dns_a_ip.address;\n";

  // The labels in the NF's order, the top-level one first: the parser fills the positions in wire
  // order, so an action per label count moves them across, piece by piece.
  size_t field = 1;
  for (u32 slot = 0; slot < DnsGetResponse::MAX_LABELS; slot++) {
    const var_t len_var = alloc_var(dns_name_field(slot, "len"), fields[field++], EXACT_NAME | HEADER_FIELD);
    if (declare) {
      len_var.declare(ingress);
    }
    for (const DnsGetResponse::slot_chunk_t &chunk : DnsGetResponse::SLOT_CHUNKS) {
      const var_t chunk_var = alloc_var(dns_name_field(slot, chunk.suffix), fields[field++], EXACT_NAME | HEADER_FIELD);
      if (declare) {
        chunk_var.declare(ingress);
      }
    }
  }
  assert(field == fields.size());

  if (declare) {
    for (u32 labels = 1; labels <= DnsGetResponse::MAX_LABELS; labels++) {
      ingress.indent();
      ingress << "action dns_name_build_" << labels << "() {\n";
      ingress.inc();
      for (u32 wire_slot = 0; wire_slot < labels; wire_slot++) {
        const u32 slot = labels - 1 - wire_slot;
        ingress.indent();
        ingress << dns_name_field(slot, "len") << " = " << dns_label_hdr(wire_slot) << ".len;\n";
        for (const DnsGetResponse::slot_chunk_t &chunk : DnsGetResponse::SLOT_CHUNKS) {
          ingress.indent();
          ingress << dns_name_field(slot, chunk.suffix) << " = " << dns_chunk_hdr(wire_slot, chunk) << ".v;\n";
        }
      }
      ingress.dec();
      ingress.indent();
      ingress << "}\n";
    }

    declare_dns_name_build("dns_name_build");
  }

  ingress_apply.indent();
  ingress_apply << "dns_name_build.apply();\n";

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::declare_dns_name_build(const code_t &name) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);
  ingress.indent();
  ingress << "table " << name << " {\n";
  ingress.inc();
  ingress.indent();
  ingress << "key = { " << DNS_LABELS_VAR << ": exact; }\n";
  ingress.indent();
  ingress << "actions = {";
  for (u32 labels = 1; labels <= DnsGetResponse::MAX_LABELS; labels++) {
    ingress << " dns_name_build_" << labels << ";";
  }
  ingress << " }\n";
  ingress.indent();
  ingress << "const entries = {\n";
  ingress.inc();
  for (u32 labels = 1; labels <= DnsGetResponse::MAX_LABELS; labels++) {
    ingress.indent();
    ingress << labels << ": dns_name_build_" << labels << "();\n";
  }
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.indent();
  ingress << "size = " << DnsGetResponse::MAX_LABELS << ";\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
}

void TofinoSynthesizer::transpile_dns_response_parser(const ParserStateDnsResponse *state, bool state_init, const std::vector<code_t> &flags) {
  coder_t &parser = get(MARKER_INGRESS_PARSER);

  transpile_dns_response_decls();

  const code_t entry = get_parser_state_name(state, state_init);
  assert(state->next && "Next state not found");
  const code_t next = get_parser_state_name(state->next, false);

  auto open_state = [&parser](const code_t &name) {
    parser.indent();
    parser << "state " << name << " {\n";
    parser.inc();
  };
  auto close_state = [&parser]() {
    parser.dec();
    parser.indent();
    parser << "}\n";
  };
  auto line = [&parser](const code_t &code) {
    parser.indent();
    parser << code << "\n";
  };
  auto label_state     = [&entry](u32 slot) { return entry + "_label_" + std::to_string(slot); };
  auto label_len_state = [&entry](u32 slot, u32 len) { return entry + "_label_" + std::to_string(slot) + "_len_" + std::to_string(len); };
  auto end_state       = [&entry](u32 labels) { return entry + "_end_" + std::to_string(labels); };

  // Nothing found and no labels yet. The pieces a label does not fill are left alone: an entry
  // matching that label does not look at them.
  open_state(entry);
  for (const code_t &flag : flags) {
    line(flag);
  }
  line(code_t(DNS_LABELS_VAR) + " = 0;");
  line(code_t(DNS_RESPONSE_FOUND_VAR) + " = 0;");
  line("transition " + label_state(0) + ";");
  close_state();

  // A label: its length byte, then the chunks its length's bits select. A zero length ends the
  // name; a label longer than a slot is not one the NF can hold.
  for (u32 slot = 0; slot < DnsGetResponse::MAX_LABELS; slot++) {
    open_state(label_state(slot));
    line("pkt.extract(" + dns_label_hdr(slot) + ");");
    line("transition select (" + dns_label_hdr(slot) + ".len) {");
    parser.inc();
    line("0: " + end_state(slot) + ";");
    for (u32 len = 1; len <= DnsGetResponse::LABEL_BYTES; len++) {
      line(std::to_string(len) + ": " + label_len_state(slot, len) + ";");
    }
    line("default: accept;");
    parser.dec();
    line("}");
    close_state();

    const code_t after = slot + 1 < DnsGetResponse::MAX_LABELS ? label_state(slot + 1) : entry + "_terminator";
    for (u32 len = 1; len <= DnsGetResponse::LABEL_BYTES; len++) {
      open_state(label_len_state(slot, len));
      for (const DnsGetResponse::slot_chunk_t &chunk : DnsGetResponse::SLOT_CHUNKS) {
        if (len & chunk.size) {
          line("pkt.extract(" + dns_chunk_hdr(slot, chunk) + ");");
        }
      }
      line("transition " + after + ";");
      close_state();
    }
  }

  // After a full name only its terminator can follow.
  open_state(entry + "_terminator");
  line("pkt.extract(" + dns_label_hdr(DnsGetResponse::MAX_LABELS) + ");");
  line("transition select (" + dns_label_hdr(DnsGetResponse::MAX_LABELS) + ".len) {");
  parser.inc();
  line("0: " + end_state(DnsGetResponse::MAX_LABELS) + ";");
  line("default: accept;");
  parser.dec();
  line("}");
  close_state();

  for (u32 labels = 0; labels <= DnsGetResponse::MAX_LABELS; labels++) {
    open_state(end_state(labels));
    line(code_t(DNS_LABELS_VAR) + " = " + std::to_string(labels) + ";");
    line("transition " + entry + "_query_tc;");
    close_state();
  }

  open_state(entry + "_query_tc");
  line("pkt.extract(hdr.dns_query_tc);");
  line("transition " + entry + "_answer;");
  close_state();

  // The record type is 16 bits into a record. Looked at ahead so that CNAMEs land in a header of
  // their own, stepped over, and the A record in one extracted once: the parser rejects a packet
  // that extracts a header twice.
  open_state(entry + "_answer");
  line("transition select (pkt.lookahead<bit<32>>()[15:0]) {");
  parser.inc();
  line("1: " + entry + "_a;");
  line("5: " + entry + "_cname;");
  line("default: accept;");
  parser.dec();
  line("}");
  close_state();

  open_state(entry + "_a");
  line("pkt.extract(hdr.dns_answer);");
  line("pkt.extract(hdr.dns_a_ip);");
  line(code_t(DNS_RESPONSE_FOUND_VAR) + " = 1;");
  line("transition " + next + ";");
  close_state();

  open_state(entry + "_cname");
  line("pkt.extract(hdr.dns_cname);");
  line("transition select (hdr.dns_cname.rd_length_lo) {");
  parser.inc();
  for (u32 len = 0; len <= DNS_CNAME_CUT; len++) {
    line(std::to_string(len) + ": " + entry + "_cname_skip;");
  }
  line("default: " + entry + "_cname_skip_cut;");
  parser.dec();
  line("}");
  close_state();

  open_state(entry + "_cname_skip");
  line("dns_counter.set(hdr.dns_cname.rd_length_lo);");
  line("transition select (dns_counter.is_zero()) {");
  parser.inc();
  line("true: " + entry + "_answer;");
  line("false: " + entry + "_cname_byte;");
  parser.dec();
  line("}");
  close_state();

  open_state(entry + "_cname_skip_cut");
  line("dns_counter.set(hdr.dns_cname.rd_length_lo);");
  line("pkt.advance(" + std::to_string(DNS_CNAME_CUT * 8) + ");");
  line("dns_counter.decrement(8w" + std::to_string(DNS_CNAME_CUT) + ");");
  line("transition select (dns_counter.is_zero()) {");
  parser.inc();
  line("true: " + entry + "_answer;");
  line("false: " + entry + "_cname_byte;");
  parser.dec();
  line("}");
  close_state();

  open_state(entry + "_cname_byte");
  line("pkt.advance(8);");
  line("dns_counter.decrement(8w1);");
  line("transition select (dns_counter.is_zero()) {");
  parser.inc();
  line("true: " + entry + "_answer;");
  line("false: " + entry + "_cname_byte;");
  parser.dec();
  line("}");
  close_state();
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::LPMLookup *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID lpm_id                             = node->get_lpm_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> value              = node->get_value();
  const klee::ref<klee::Expr> match              = node->get_match();

  const LPM *lpm = get_tofino_ds<LPM>(ep, lpm_id);

  transpile_lpm_decl(lpm, keys, value);

  const std::vector<var_t> &key_vars = lpm_keys_vars.at(lpm->id);
  assert(key_vars.size() == keys.size());

  const bool reads_dns_name =
      std::any_of(key_vars.begin(), key_vars.end(), [](const var_t &var) { return var.name.rfind(DNS_NAME_FIELD_PREFIX, 0) == 0; });
  for (const EPNode *before = reads_dns_name ? ep_node->get_prev() : nullptr; before; before = before->get_prev()) {
    const ModuleType type = before->get_module()->get_type();
    if (type == ModuleType::Tofino_DnsGetResponse || dns_name_rebuilt.contains(before)) {
      break;
    }
    if (type == ModuleType::Tofino_Recirculate) {
      const code_t table = "dns_name_build_again_" + std::to_string(ep_node->get_id());
      declare_dns_name_build(table);
      ingress_apply.indent();
      ingress_apply << table << ".apply();\n";
      dns_name_rebuilt.insert(ep_node);
      break;
    }
  }

  for (size_t i = 0; i < keys.size(); i++) {
    const code_t key_code = transpiler.transpile(keys[i]);
    if (key_code == key_vars[i].name) {
      continue; // Matched as it is.
    }
    ingress_apply.indent();
    ingress_apply << key_vars[i].name << " = " << key_code << ";\n";
  }

  var_t hit_var = alloc_var("hit", match, FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, lpm_id + ".apply().hit");

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableRead *node) {
  const DS_ID fcfs_ct_id                         = node->get_fcfs_ct_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> value              = node->get_value();
  const std::optional<symbol_t> hit              = node->get_map_has_this_key();

  const FCFSCachedTable *fcfs_ct = get_tofino_ds<FCFSCachedTable>(ep, fcfs_ct_id);
  const bdd_node_id_t node_id    = node->get_node()->get_id();

  const fcfs_ct_internals_t fcfs_ct_internals = fcfs_ct_get_internals(fcfs_ct);

  transpile_fcfs_ct_decl(fcfs_ct, ep_node);

  const Table *table = fcfs_ct->get_table(node_id);
  assert(table && "Table not found");
  transpile_table_decl(table, fcfs_ct_internals.keys, {value}, false);

  const std::optional<var_t> value_var = ingress_vars.get(value);
  assert_or_panic(value_var.has_value(), "Value variable from table not found");

  const Hash *hash = fcfs_ct->get_hash(node_id);
  assert(hash && "Hash not found");

  std::vector<code_t> hash_inputs;
  for (const var_t &key_var : fcfs_ct_internals.keys) {
    hash_inputs.push_back(key_var.name);
  }

  code_t hash_calculator;
  code_t hash_value;
  transpile_fcfs_ct_hash_calculation(hash, hash_inputs, value_var.value(), hash_calculator, hash_value);

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  for (size_t i = 0; i < keys.size(); i++) {
    const klee::ref<klee::Expr> key_expr = keys[i];
    const var_t &key_var                 = fcfs_ct_internals.keys[i];
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_expr) << ";\n";
  }

  const var_t hit_var = hit.has_value() ? alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA)
                                        : alloc_var("hit", 32, EXACT_NAME | FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");

  // Only consult the dataplane cache on a table miss: the hash calculator writes the slot into the
  // value variable's low bits, which on a hit would clobber the index the controller installed.
  ingress_apply.indent();
  ingress_apply << "if (!" << hit_var.name << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hash_calculator << "();\n";

  const code_t is_alive_var_name = create_unique_name("fcfs_ct_is_alive");
  ingress_apply.indent();
  ingress_apply << "bool " << is_alive_var_name << " = ";
  ingress_apply << fcfs_ct_internals.liveness_query << ".execute(" << value_var->name << ");\n";

  ingress_apply.indent();
  ingress_apply << "if (" << is_alive_var_name << ") {\n";
  ingress_apply.inc();

  // A flag per part of the key: a count they all added to would chain their registers, a stage each.
  const code_t key_match_var_name = create_unique_name("key_match");
  code_t all_parts_match;

  for (size_t i = 0; i < fcfs_ct->cache_keys.size(); i++) {
    const code_t part_matches = key_match_var_name + "_" + std::to_string(i);
    ingress.indent();
    ingress << "bit<8> " << part_matches << " = 0;\n";
    all_parts_match += (i == 0 ? "" : " && ") + part_matches + " == 1";

    coder_t action_body;
    action_body.indent();
    action_body << part_matches << " = " << fcfs_ct_internals.keys_reg_actions.at({fcfs_ct->cache_keys[i].id, RegisterActionType::CheckValue})
                << ".execute(" << hash_value << ");\n";

    const code_t action_name = fcfs_ct_id + "_check_key_" + std::to_string(i) + "_" + std::to_string(node_id);
    transpile_action_decl(action_name, action_body.split_lines());

    ingress_apply.indent();
    ingress_apply << action_name << "();\n";
  }

  ingress_apply.indent();
  ingress_apply << "if (" << all_parts_match << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hit_var.name << " = true;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableReadInsert *node) {
  const DS_ID fcfs_ct_id                         = node->get_fcfs_ct_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> read_value         = node->get_read_value();
  const klee::ref<klee::Expr> write_value        = node->get_write_value();
  const std::optional<symbol_t> hit              = node->get_map_has_this_key();
  const symbol_t &cached_insert_success          = node->get_cached_insert_success();

  const FCFSCachedTable *fcfs_ct = get_tofino_ds<FCFSCachedTable>(ep, fcfs_ct_id);
  const bdd_node_id_t node_id    = node->get_node()->get_id();

  const fcfs_ct_internals_t fcfs_ct_internals = fcfs_ct_get_internals(fcfs_ct);

  transpile_fcfs_ct_decl(fcfs_ct, ep_node);

  const Table *table = fcfs_ct->get_table(node_id);
  assert(table && "Table not found");
  transpile_table_decl(table, fcfs_ct_internals.keys, {read_value}, false);

  const std::optional<var_t> value_var = ingress_vars.get(read_value);
  assert_or_panic(value_var.has_value(), "Value variable from table not found");

  const Hash *hash = fcfs_ct->get_hash(node_id);
  assert(hash && "Hash not found");

  std::vector<code_t> hash_inputs;
  for (const var_t &key_var : fcfs_ct_internals.keys) {
    hash_inputs.push_back(key_var.name);
  }

  code_t hash_calculator;
  code_t hash_value;
  transpile_fcfs_ct_hash_calculation(hash, hash_inputs, value_var.value(), hash_calculator, hash_value);

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  for (size_t i = 0; i < keys.size(); i++) {
    const klee::ref<klee::Expr> key_expr = keys[i];
    const var_t &key_var                 = fcfs_ct_internals.keys[i];
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_expr) << ";\n";
  }

  const var_t hit_var = hit.has_value() ? alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA)
                                        : alloc_var("hit", 32, EXACT_NAME | FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");

  const var_t cached_insert_success_var = alloc_var("cached_insert_success", cached_insert_success.expr);
  cached_insert_success_var.declare(ingress_apply, "0");

  const code_t punt_var = declare_punt_gate_var(ingress_apply, ep_node);

  ingress_apply.indent();
  ingress_apply << "if (!" << hit_var.name << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hash_calculator << "();\n";

  const code_t is_alive_var_name = create_unique_name("fcfs_ct_is_alive");
  ingress_apply.indent();
  ingress_apply << "bool " << is_alive_var_name << " = ";
  ingress_apply << fcfs_ct_internals.liveness_query_and_refresh << ".execute(" << value_var->name << ");\n";

  ingress_apply.indent();
  ingress_apply << "if (" << is_alive_var_name << ") {\n";
  ingress_apply.inc();

  const code_t key_match_var_name = create_unique_name("key_match");
  code_t all_parts_match;

  for (size_t i = 0; i < fcfs_ct->cache_keys.size(); i++) {
    const code_t part_matches = key_match_var_name + "_" + std::to_string(i);
    ingress.indent();
    ingress << "bit<8> " << part_matches << " = 0;\n";
    all_parts_match += (i == 0 ? "" : " && ") + part_matches + " == 1";

    coder_t action_body;
    action_body.indent();
    action_body << part_matches << " = " << fcfs_ct_internals.keys_reg_actions.at({fcfs_ct->cache_keys[i].id, RegisterActionType::CheckValue})
                << ".execute(" << hash_value << ");\n";

    const code_t action_name = fcfs_ct_id + "_check_key_" + std::to_string(i) + "_" + std::to_string(node_id);
    transpile_action_decl(action_name, action_body.split_lines());

    ingress_apply.indent();
    ingress_apply << action_name << "();\n";
  }

  ingress_apply.indent();
  ingress_apply << "if (" << all_parts_match << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hit_var.name << " = true;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  // The slot is another live flow's: the packet goes to the controller, gated.
  transpile_punt_gate_claim(fcfs_ct_internals.punt_gate_claim, hash_value, punt_var, ep_node);

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "} else {\n";
  ingress_apply.inc();

  for (const Register &reg_key : fcfs_ct->cache_keys) {
    ingress_apply.indent();
    ingress_apply << fcfs_ct_internals.keys_reg_actions.at({reg_key.id, RegisterActionType::Write}) << ".execute(" << hash_value << ");\n";
  }

  // HACK
  var_t value_written_var = *value_var;
  value_written_var.expr  = write_value;
  ingress_vars.insert_back(value_written_var, true);

  ingress_apply.indent();
  ingress_apply << cached_insert_success_var.name << " = 1;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableInsert *node) {
  const DS_ID fcfs_ct_id                         = node->get_fcfs_ct_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> value              = node->get_value();
  const symbol_t &cached_insert_success          = node->get_success();

  const FCFSCachedTable *fcfs_ct = get_tofino_ds<FCFSCachedTable>(ep, fcfs_ct_id);
  const bdd_node_id_t node_id    = node->get_node()->get_id();

  const fcfs_ct_internals_t fcfs_ct_internals = fcfs_ct_get_internals(fcfs_ct);

  transpile_fcfs_ct_decl(fcfs_ct, ep_node);

  const Hash *hash = fcfs_ct->get_hash(node_id);
  assert(hash && "Hash not found");

  std::vector<code_t> hash_inputs;
  for (const var_t &key_var : fcfs_ct_internals.keys) {
    hash_inputs.push_back(key_var.name);
  }

  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const var_t value_var = alloc_var("fcfs_ct_value", value);
  value_var.declare(ingress, "0");

  code_t hash_calculator;
  code_t hash_value;
  transpile_fcfs_ct_hash_calculation(hash, hash_inputs, value_var, hash_calculator, hash_value);

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  for (size_t i = 0; i < keys.size(); i++) {
    const klee::ref<klee::Expr> key_expr = keys[i];
    const var_t &key_var                 = fcfs_ct_internals.keys[i];
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_expr) << ";\n";
  }

  const var_t cached_insert_success_var = alloc_var("cached_insert_success", cached_insert_success.expr);
  cached_insert_success_var.declare(ingress_apply, "0");

  ingress_apply.indent();
  ingress_apply << hash_calculator << "();\n";

  const code_t is_alive_var_name = create_unique_name("fcfs_ct_is_alive");
  ingress_apply.indent();
  ingress_apply << "bool " << is_alive_var_name << " = ";
  ingress_apply << fcfs_ct_internals.liveness_query_and_refresh << ".execute((bit<32>)" << hash_value << ");\n";

  const code_t punt_var = declare_punt_gate_var(ingress_apply, ep_node);

  ingress_apply.indent();
  ingress_apply << "if (!" << is_alive_var_name << ") {\n";
  ingress_apply.inc();

  for (const Register &reg_key : fcfs_ct->cache_keys) {
    ingress_apply.indent();
    ingress_apply << fcfs_ct_internals.keys_reg_actions.at({reg_key.id, RegisterActionType::Write}) << ".execute(" << hash_value << ");\n";
  }

  ingress_apply.indent();
  ingress_apply << cached_insert_success_var.name << " = 1;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  // The slot is another live flow's: the packet goes to the controller, gated.
  transpile_punt_gate_claim(fcfs_ct_internals.punt_gate_claim, hash_value, punt_var, ep_node);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedTableIsIndexAllocated *node) {
  const DS_ID fcfs_ct_id            = node->get_fcfs_ct_id();
  const klee::ref<klee::Expr> index = node->get_index();
  const symbol_t &is_allocated      = node->get_is_allocated();

  const FCFSCachedTable *fcfs_ct = get_tofino_ds<FCFSCachedTable>(ep, fcfs_ct_id);

  const fcfs_ct_internals_t fcfs_ct_internals = fcfs_ct_get_internals(fcfs_ct);

  transpile_fcfs_ct_decl(fcfs_ct, ep_node);

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const code_t index_pre_transpilatation = transpiler.transpile(index);
  const var_t value_var                  = alloc_var("index", index);
  value_var.declare(ingress_apply, index_pre_transpilatation);

  const var_t is_allocated_var = alloc_var("is_allocated", is_allocated.expr);
  is_allocated_var.declare(ingress_apply, "0");

  ingress_apply.indent();
  ingress_apply << "if(" << fcfs_ct_internals.liveness_query + ".execute(" + value_var.name + ")"
                << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << is_allocated_var.name << " = 1;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

TofinoSynthesizer::fcfs_cs_internals_t TofinoSynthesizer::fcfs_cs_get_internals(const FCFSCachedSet *fcfs_cs) {
  fcfs_cs_internals_t internals;

  internals.liveness_query             = build_register_action_name(&fcfs_cs->reg_liveness, RegisterActionType::QueryTimestamp);
  internals.liveness_query_and_refresh = build_register_action_name(&fcfs_cs->reg_liveness, RegisterActionType::QueryAndRefreshTimestamp);
  internals.punt_gate_claim            = build_register_action_name(&fcfs_cs->reg_punt_gate, RegisterActionType::ClaimIfStale);

  for (size_t i = 0; i < fcfs_cs->keys_sizes.size(); i++) {
    const code_t key_name = fcfs_cs->id + "_key_" + std::to_string(fcfs_cs->keys_sizes[i]) + "b_" + std::to_string(i);
    if (std::optional<var_t> key_var = ingress_vars.get(key_name)) {
      internals.keys.push_back(key_var.value());
      continue;
    }
    const var_t key_var = alloc_var(key_name, fcfs_cs->keys_sizes.at(i), EXACT_NAME | SKIP_STACK_ALLOC | IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(key_var);
    internals.keys.push_back(key_var);
  }

  for (const Register &reg : fcfs_cs->cache_keys) {
    for (const RegisterActionType &action_type : reg.actions) {
      const code_t action_name                          = build_register_action_name(&reg, action_type);
      internals.keys_reg_actions[{reg.id, action_type}] = action_name;
    }
  }

  return internals;
}

TofinoSynthesizer::fcfs_ct_internals_t TofinoSynthesizer::fcfs_ct_get_internals(const FCFSCachedTable *fcfs_ct) {
  fcfs_ct_internals_t internals;

  internals.liveness_query             = build_register_action_name(&fcfs_ct->reg_liveness, RegisterActionType::QueryTimestamp);
  internals.liveness_query_and_refresh = build_register_action_name(&fcfs_ct->reg_liveness, RegisterActionType::QueryAndRefreshTimestamp);
  internals.punt_gate_claim            = build_register_action_name(&fcfs_ct->reg_punt_gate, RegisterActionType::ClaimIfStale);

  for (size_t i = 0; i < fcfs_ct->keys_sizes.size(); i++) {
    const code_t key_name = fcfs_ct->id + "_key_" + std::to_string(fcfs_ct->keys_sizes[i]) + "b_" + std::to_string(i);
    if (std::optional<var_t> key_var = ingress_vars.get(key_name)) {
      internals.keys.push_back(key_var.value());
      continue;
    }
    const var_t key_var = alloc_var(key_name, fcfs_ct->keys_sizes.at(i), EXACT_NAME | SKIP_STACK_ALLOC | IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(key_var);
    internals.keys.push_back(key_var);
  }

  for (const Register &reg : fcfs_ct->cache_keys) {
    for (const RegisterActionType &action_type : reg.actions) {
      const code_t action_name                          = build_register_action_name(&reg, action_type);
      internals.keys_reg_actions[{reg.id, action_type}] = action_name;
    }
  }

  return internals;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedSetRead *node) {
  const DS_ID fcfs_cs_id                         = node->get_fcfs_cs_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const symbol_t hit                             = node->get_map_has_this_key();

  const FCFSCachedSet *fcfs_cs = get_tofino_ds<FCFSCachedSet>(ep, fcfs_cs_id);
  const bdd_node_id_t node_id  = node->get_node()->get_id();

  const fcfs_cs_internals_t fcfs_cs_internals = fcfs_cs_get_internals(fcfs_cs);

  transpile_fcfs_cs_decl(fcfs_cs, ep_node);

  const Table *table = fcfs_cs->get_table(node_id);
  assert(table && "Table not found");
  transpile_table_decl(table, fcfs_cs_internals.keys, {}, true);

  const Hash *hash = fcfs_cs->get_hash(node_id);
  assert(hash && "Hash not found");

  std::vector<code_t> hash_inputs;
  for (const var_t &key_var : fcfs_cs_internals.keys) {
    hash_inputs.push_back(key_var.name);
  }

  code_t hash_calculator;
  code_t hash_value;
  transpile_hash_calculation(hash, hash_inputs, hash_calculator, hash_value);

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  for (size_t i = 0; i < keys.size(); i++) {
    const klee::ref<klee::Expr> key_expr = keys[i];
    const var_t &key_var                 = fcfs_cs_internals.keys[i];
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_expr) << ";\n";
  }

  const var_t hit_var = alloc_var("hit", hit.expr, FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");

  ingress_apply.indent();
  ingress_apply << hash_calculator << "();\n";

  const code_t is_alive_var_name = create_unique_name("fcfs_cs_is_alive");
  ingress_apply.indent();
  ingress_apply << "bool " << is_alive_var_name << " = ";
  ingress_apply << fcfs_cs_internals.liveness_query << ".execute(" << hash_value << ");\n";

  ingress_apply.indent();
  ingress_apply << "if (";
  ingress_apply << "!" << hit_var.name;
  ingress_apply << " && ";
  ingress_apply << is_alive_var_name;
  ingress_apply << ") {\n";
  ingress_apply.inc();

  const code_t key_match_var_name = create_unique_name("key_match");
  code_t all_parts_match;

  for (size_t i = 0; i < fcfs_cs->cache_keys.size(); i++) {
    const code_t part_matches = key_match_var_name + "_" + std::to_string(i);
    ingress.indent();
    ingress << "bit<8> " << part_matches << " = 0;\n";
    all_parts_match += (i == 0 ? "" : " && ") + part_matches + " == 1";

    coder_t action_body;
    action_body.indent();
    action_body << part_matches << " = " << fcfs_cs_internals.keys_reg_actions.at({fcfs_cs->cache_keys[i].id, RegisterActionType::CheckValue})
                << ".execute(" << hash_value << ");\n";

    const code_t action_name = fcfs_cs_id + "_check_key_" + std::to_string(i) + "_" + std::to_string(node_id);
    transpile_action_decl(action_name, action_body.split_lines());

    ingress_apply.indent();
    ingress_apply << action_name << "();\n";
  }

  ingress_apply.indent();
  ingress_apply << "if (" << all_parts_match << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hit_var.name << " = true;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedSetReadInsert *node) {
  const DS_ID fcfs_cs_id                         = node->get_fcfs_cs_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const std::optional<symbol_t> hit              = node->get_map_has_this_key();
  const symbol_t &cached_insert_success          = node->get_cached_insert_success();

  const FCFSCachedSet *fcfs_cs = get_tofino_ds<FCFSCachedSet>(ep, fcfs_cs_id);
  const bdd_node_id_t node_id  = node->get_node()->get_id();

  const fcfs_cs_internals_t fcfs_cs_internals = fcfs_cs_get_internals(fcfs_cs);

  transpile_fcfs_cs_decl(fcfs_cs, ep_node);

  const Table *table = fcfs_cs->get_table(node_id);
  assert(table && "Table not found");
  transpile_table_decl(table, fcfs_cs_internals.keys, {}, true);

  const Hash *hash = fcfs_cs->get_hash(node_id);
  assert(hash && "Hash not found");

  std::vector<code_t> hash_inputs;
  for (const var_t &key_var : fcfs_cs_internals.keys) {
    hash_inputs.push_back(key_var.name);
  }

  code_t hash_calculator;
  code_t hash_value;
  transpile_hash_calculation(hash, hash_inputs, hash_calculator, hash_value);

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  for (size_t i = 0; i < keys.size(); i++) {
    const klee::ref<klee::Expr> key_expr = keys[i];
    const var_t &key_var                 = fcfs_cs_internals.keys[i];
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_expr) << ";\n";
  }

  const var_t hit_var = hit.has_value() ? alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA)
                                        : alloc_var("hit", 32, EXACT_NAME | FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");

  const var_t cached_insert_success_var = alloc_var("cached_insert_success", cached_insert_success.expr);
  cached_insert_success_var.declare(ingress_apply, "0");

  const code_t punt_var = declare_punt_gate_var(ingress_apply, ep_node);

  ingress_apply.indent();
  ingress_apply << "if (!" << hit_var.name << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hash_calculator << "();\n";

  const code_t is_alive_var_name = create_unique_name("fcfs_cs_is_alive");
  ingress_apply.indent();
  ingress_apply << "bool " << is_alive_var_name << " = ";
  ingress_apply << fcfs_cs_internals.liveness_query_and_refresh << ".execute(" << hash_value << ");\n";

  ingress_apply.indent();
  ingress_apply << "if (" << is_alive_var_name << ") {\n";
  ingress_apply.inc();

  const code_t key_match_var_name = create_unique_name("key_match");
  code_t all_parts_match;

  for (size_t i = 0; i < fcfs_cs->cache_keys.size(); i++) {
    const code_t part_matches = key_match_var_name + "_" + std::to_string(i);
    ingress.indent();
    ingress << "bit<8> " << part_matches << " = 0;\n";
    all_parts_match += (i == 0 ? "" : " && ") + part_matches + " == 1";

    coder_t action_body;
    action_body.indent();
    action_body << part_matches << " = " << fcfs_cs_internals.keys_reg_actions.at({fcfs_cs->cache_keys[i].id, RegisterActionType::CheckValue})
                << ".execute(" << hash_value << ");\n";

    const code_t action_name = fcfs_cs_id + "_check_key_" + std::to_string(i) + "_" + std::to_string(node_id);
    transpile_action_decl(action_name, action_body.split_lines());

    ingress_apply.indent();
    ingress_apply << action_name << "();\n";
  }

  ingress_apply.indent();
  ingress_apply << "if (" << all_parts_match << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << hit_var.name << " = true;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  // The slot is another live flow's: the packet goes to the controller, gated.
  transpile_punt_gate_claim(fcfs_cs_internals.punt_gate_claim, hash_value, punt_var, ep_node);

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "} else {\n";
  ingress_apply.inc();

  for (const Register &reg_key : fcfs_cs->cache_keys) {
    ingress_apply.indent();
    ingress_apply << fcfs_cs_internals.keys_reg_actions.at({reg_key.id, RegisterActionType::Write}) << ".execute(" << hash_value << ");\n";
  }

  ingress_apply.indent();
  ingress_apply << cached_insert_success_var.name << " = 1;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FCFSCachedSetInsert *node) {
  const DS_ID fcfs_cs_id                         = node->get_fcfs_cs_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const symbol_t &cached_insert_success          = node->get_success();

  const FCFSCachedSet *fcfs_cs = get_tofino_ds<FCFSCachedSet>(ep, fcfs_cs_id);
  const bdd_node_id_t node_id  = node->get_node()->get_id();

  const fcfs_cs_internals_t fcfs_cs_internals = fcfs_cs_get_internals(fcfs_cs);

  transpile_fcfs_cs_decl(fcfs_cs, ep_node);

  const Hash *hash = fcfs_cs->get_hash(node_id);
  assert(hash && "Hash not found");

  std::vector<code_t> hash_inputs;
  for (const var_t &key_var : fcfs_cs_internals.keys) {
    hash_inputs.push_back(key_var.name);
  }

  code_t hash_calculator;
  code_t hash_value;
  transpile_hash_calculation(hash, hash_inputs, hash_calculator, hash_value);

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  for (size_t i = 0; i < keys.size(); i++) {
    const klee::ref<klee::Expr> key_expr = keys[i];
    const var_t &key_var                 = fcfs_cs_internals.keys[i];
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_expr) << ";\n";
  }

  const var_t cached_insert_success_var = alloc_var("cached_insert_success", cached_insert_success.expr);
  cached_insert_success_var.declare(ingress_apply, "0");

  ingress_apply.indent();
  ingress_apply << hash_calculator << "();\n";

  const code_t is_alive_var_name = create_unique_name("fcfs_cs_is_alive");
  ingress_apply.indent();
  ingress_apply << "bool " << is_alive_var_name << " = ";
  ingress_apply << fcfs_cs_internals.liveness_query_and_refresh << ".execute(" << hash_value << ");\n";

  const code_t punt_var = declare_punt_gate_var(ingress_apply, ep_node);

  ingress_apply.indent();
  ingress_apply << "if (!" << is_alive_var_name << ") {\n";
  ingress_apply.inc();

  for (const Register &reg_key : fcfs_cs->cache_keys) {
    ingress_apply.indent();
    ingress_apply << fcfs_cs_internals.keys_reg_actions.at({reg_key.id, RegisterActionType::Write}) << ".execute(" << hash_value << ");\n";
  }

  ingress_apply.indent();
  ingress_apply << cached_insert_success_var.name << " = 1;\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  // The slot is another live flow's: the packet goes to the controller, gated.
  transpile_punt_gate_claim(fcfs_cs_internals.punt_gate_claim, hash_value, punt_var, ep_node);

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::declare_digests_of_controller_filled_caches() {
  const TofinoContext *tofino_ctx = target_ep->get_ctx().get_target_ctx<TofinoContext>();
  std::vector<const CacheTable *> caches;
  for (const auto &[id, ds] : tofino_ctx->get_data_structures().get_data_per_id()) {
    if (const CacheTable *cache_table = dynamic_cast<const CacheTable *>(ds); cache_table && !declared_ds.contains(cache_table->digest.id)) {
      caches.push_back(cache_table);
    }
  }
  std::sort(caches.begin(), caches.end(), [](const CacheTable *a, const CacheTable *b) { return a->id < b->id; });

  // Packed only on a digest_type nothing sets: declared, never raised.
  for (const CacheTable *cache_table : caches) {
    const Digest &digest = cache_table->digest;
    transpile_digest_decl(&digest);
    std::vector<code_t> fields;
    for (size_t i = 0; i < digest.fields.size(); i++) {
      const code_t name     = digest.id + "_field_" + std::to_string(i);
      const var_t field_var = alloc_var(name, digest.fields[i], SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
      declare_var_in_ingress_metadata(field_var);
      fields.push_back(field_var.name);
    }
    transpile_digest(digest, fields);
  }
}

void TofinoSynthesizer::transpile_digest(const Digest &digest, const std::vector<code_t> &fields) {
  coder_t &ingress_deparser_apply = get(MARKER_INGRESS_DEPARSER_APPLY);

  ingress_deparser_apply.indent();
  ingress_deparser_apply << "if (";
  ingress_deparser_apply << "ig_dprsr_md.digest_type == " << digest.digest_type;
  ingress_deparser_apply << ") {\n";

  ingress_deparser_apply.inc();

  ingress_deparser_apply.indent();
  ingress_deparser_apply << digest.id << ".pack({\n";
  ingress_deparser_apply.inc();

  for (const code_t &field : fields) {
    ingress_deparser_apply.indent();
    ingress_deparser_apply << field << ",\n";
  }

  ingress_deparser_apply.dec();
  ingress_deparser_apply.indent();
  ingress_deparser_apply << "});\n";

  ingress_deparser_apply.dec();
  ingress_deparser_apply.indent();
  ingress_deparser_apply << "}\n";
  ingress_deparser_apply << "\n";
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::HHTableRead *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID hh_table_id                        = node->get_hh_table_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  klee::ref<klee::Expr> index                    = node->get_value();
  std::optional<symbol_t> hit                    = node->get_hit();
  assert(hit.has_value() && "Hit is not a variable");

  const HHTable *hh_table = get_tofino_ds<HHTable>(ep, hh_table_id);

  const bdd_node_id_t node_id = node->get_node()->get_id();
  const Table *table          = hh_table->get_table(node_id);
  assert(table && "Table not found");

  std::vector<var_t> keys_vars;
  transpile_table_decl(table, keys, {index}, false, keys_vars);
  assert(keys_vars.size() == keys.size());

  transpile_register_decl(&hh_table->cached_counters);
  assert(hh_table->cached_counters.actions.size() == 1);
  const RegisterActionType cached_counters_action_type = *hh_table->cached_counters.actions.begin();
  const code_t cached_counters_action_name             = build_register_action_name(&hh_table->cached_counters, cached_counters_action_type, ep_node);
  transpile_register_action_decl(&hh_table->cached_counters, cached_counters_action_name, cached_counters_action_type);

  transpile_register_decl(&hh_table->packet_sampler);
  assert(hh_table->packet_sampler.actions.size() == 1);
  const RegisterActionType packet_sampler_action_type = *hh_table->packet_sampler.actions.begin();
  const code_t packet_sampler_action_name             = build_register_action_name(&hh_table->packet_sampler, packet_sampler_action_type, ep_node);
  transpile_register_action_decl(&hh_table->packet_sampler, packet_sampler_action_name, packet_sampler_action_type);

  for (const Hash &hash : hh_table->hashes) {
    transpile_hash_decl(&hash);
  }

  ingress << "\n";

  std::vector<code_t> cms_rows_actions;
  for (const Register &cms_row : hh_table->count_min_sketch) {
    transpile_register_decl(&cms_row);
    assert(cms_row.actions.size() == 1);
    const RegisterActionType cms_row_action_type = *cms_row.actions.begin();
    const code_t cms_row_action_name             = build_register_action_name(&cms_row, cms_row_action_type, ep_node);
    transpile_register_action_decl(&cms_row, cms_row_action_name, cms_row_action_type);
    cms_rows_actions.push_back(cms_row_action_name);
  }

  transpile_register_decl(&hh_table->threshold);
  assert(hh_table->threshold.actions.size() == 1);
  const RegisterActionType threshold_action_type = *hh_table->threshold.actions.begin();
  const code_t threshold_action_name             = build_register_action_name(&hh_table->threshold, threshold_action_type, ep_node);
  const code_t threshold_value_cmp               = threshold_action_name + "_cmp";
  ingress.indent();
  ingress << Transpiler::type_from_size(32) << " " << threshold_value_cmp << ";\n";
  transpile_register_action_decl(&hh_table->threshold, threshold_action_name, threshold_action_type);

  const bits_t cms_value_size   = hh_table->count_min_sketch[0].value_size;
  const var_t cms_min_value_var = alloc_var(hh_table_id + "_cms_min", cms_value_size, EXACT_NAME | SKIP_STACK_ALLOC | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(cms_min_value_var);

  transpile_digest_decl(&hh_table->digest);

  for (const var_t &key_var : keys_vars) {
    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  const var_t hit_var = alloc_var("hit", hit->expr, FORCE_BOOL | IS_INGRESS_METADATA);
  assign_hit(hit_var, ingress_apply, table->id + ".apply().hit");

  const code_t packet_sampler_out_value = packet_sampler_action_name + "_out_value";
  ingress_apply.indent();
  ingress_apply << Transpiler::type_from_size(hh_table->packet_sampler.value_size) << " " << packet_sampler_out_value;
  ingress_apply << " = ";
  ingress_apply << packet_sampler_action_name << ".execute(0);\n";

  ingress_apply.indent();
  ingress_apply << "if (" << packet_sampler_out_value << " == 1) {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << "if (" << hit_var.name << ") {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << cached_counters_action_name << ".execute(" << transpiler.transpile(index) << ");\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "} else {\n";
  ingress_apply.inc();

  std::vector<code_t> hashes;
  std::vector<code_t> hash_calculators;
  for (size_t i = 0; i < hh_table->hashes.size(); i++) {
    std::vector<code_t> hash_inputs;
    for (const var_t &key_var : keys_vars) {
      hash_inputs.push_back(key_var.name);
    }

    code_t hash_calculator;
    code_t output_hash;
    transpile_hash_calculation(&hh_table->hashes[i], hash_inputs, hash_calculator, output_hash);

    hashes.push_back(output_hash);
    hash_calculators.push_back(hash_calculator);
  }

  assert(hashes.size() == cms_rows_actions.size());

  std::vector<code_t> cms_rows_values;
  std::vector<code_t> cms_rows_values_calculators;
  for (size_t i = 0; i < cms_rows_actions.size(); i++) {
    const Register &cms_row      = hh_table->count_min_sketch[i];
    const code_t &cms_row_action = cms_rows_actions[i];
    const code_t &hash           = hashes[i];

    const code_t cms_row_value = cms_row.id + "_value";

    ingress.indent();
    ingress << Transpiler::type_from_size(cms_row.value_size) << " " << cms_row_value << ";\n";

    cms_rows_values.push_back(cms_row_value);

    coder_t cms_row_calculation_body;

    cms_row_calculation_body.indent();
    cms_row_calculation_body << cms_row_value << " = " << cms_row_action << ".execute(" << hash << ");\n";

    const code_t cms_row_calculation = cms_row_action + "_execute";
    transpile_action_decl(cms_row_calculation, cms_row_calculation_body.split_lines());

    cms_rows_values_calculators.push_back(cms_row_calculation);
  }

  for (const code_t &hash_calculator : hash_calculators) {
    ingress_apply.indent();
    ingress_apply << hash_calculator << "();\n";
  }

  for (const code_t &cms_row_value_calculator : cms_rows_values_calculators) {
    ingress_apply.indent();
    ingress_apply << cms_row_value_calculator << "();\n";
  }

  for (size_t i = 0; i < cms_rows_values.size(); i++) {
    const code_t &cms_row_value = cms_rows_values[i];

    ingress_apply.indent();
    if (i == 0) {
      ingress_apply << cms_min_value_var.name << " = " << cms_row_value << ";\n";
    } else {
      ingress_apply << cms_min_value_var.name << " = min(" << cms_min_value_var.name << ", " << cms_row_value << ");\n";
    }
  }

  ingress_apply.indent();
  ingress_apply << threshold_value_cmp << " = " << cms_min_value_var.name << ";\n";

  const code_t threshold_diff = hh_table_id + "_threshold_diff";
  ingress_apply.indent();
  ingress_apply << Transpiler::type_from_size(cms_value_size) << " " << threshold_diff << " = ";
  ingress_apply << threshold_action_name << ".execute(0);\n";

  ingress_apply.indent();
  ingress_apply << "if (" << threshold_value_cmp << "[31:31] == 0) {\n";
  ingress_apply.inc();

  ingress_apply.indent();
  ingress_apply << "ig_dprsr_md.digest_type = " << hh_table->digest.digest_type << ";\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  std::vector<code_t> digest_fields;
  for (const var_t &key_var : keys_vars) {
    digest_fields.push_back(key_var.name);
  }
  digest_fields.push_back(cms_min_value_var.name);
  transpile_digest(hh_table->digest, digest_fields);

  return EPVisitor::Action::doChildren;
}

std::unordered_map<RegisterActionType, std::vector<code_t>> TofinoSynthesizer::cms_get_rows_reg_actions(const CountMinSketch *cms) {
  std::unordered_map<RegisterActionType, std::vector<code_t>> cms_rows_reg_actions;

  for (const Register &cms_row : cms->rows) {
    for (const RegisterActionType &action_type : cms_row.actions) {
      const code_t cms_row_action_name = build_register_action_name(&cms_row, action_type);
      cms_rows_reg_actions[action_type].push_back(cms_row_action_name);
    }
  }

  return cms_rows_reg_actions;
}

std::unordered_map<RegisterActionType, std::vector<code_t>> TofinoSynthesizer::bf_get_rows_reg_actions(const BloomFilter *bf) {
  std::unordered_map<RegisterActionType, std::vector<code_t>> bf_rows_reg_actions;

  for (const Register &bf_row : bf->rows) {
    for (const RegisterActionType &action_type : bf_row.actions) {
      const code_t bf_row_action_name = build_register_action_name(&bf_row, action_type);
      bf_rows_reg_actions[action_type].push_back(bf_row_action_name);
    }
  }

  return bf_rows_reg_actions;
}

std::unordered_map<RegisterActionType, std::vector<code_t>> TofinoSynthesizer::cms_get_rows_actions(const CountMinSketch *cms) {
  std::unordered_map<RegisterActionType, std::vector<code_t>> cms_rows_actions;

  const std::unordered_map<RegisterActionType, std::vector<code_t>> cms_rows_reg_actions = cms_get_rows_reg_actions(cms);

  for (const auto &[action_type, reg_actions] : cms_rows_reg_actions) {
    for (const code_t &reg_action : reg_actions) {
      const code_t cms_row_action = reg_action + "_execute";
      cms_rows_actions[action_type].push_back(cms_row_action);
    }
  }

  return cms_rows_actions;
}

std::unordered_map<RegisterActionType, std::vector<code_t>> TofinoSynthesizer::bf_get_rows_actions(const BloomFilter *bf) {
  std::unordered_map<RegisterActionType, std::vector<code_t>> bf_rows_actions;

  const std::unordered_map<RegisterActionType, std::vector<code_t>> bf_rows_reg_actions = bf_get_rows_reg_actions(bf);

  for (const auto &[action_type, reg_actions] : bf_rows_reg_actions) {
    for (const code_t &reg_action : reg_actions) {
      const code_t bf_row_action = reg_action + "_execute";
      bf_rows_actions[action_type].push_back(bf_row_action);
    }
  }

  return bf_rows_actions;
}

std::unordered_map<RegisterActionType, std::vector<code_t>> TofinoSynthesizer::cms_get_rows_values(const CountMinSketch *cms) {
  std::unordered_map<RegisterActionType, std::vector<code_t>> cms_rows_values;

  const std::unordered_map<RegisterActionType, std::vector<code_t>> cms_rows_reg_actions = cms_get_rows_reg_actions(cms);

  for (const auto &[action_type, reg_actions] : cms_rows_reg_actions) {
    for (const code_t &reg_action : reg_actions) {
      const code_t cms_row_value = reg_action + "_value";
      cms_rows_values[action_type].push_back(cms_row_value);
    }
  }

  return cms_rows_values;
}

std::unordered_map<RegisterActionType, std::vector<code_t>> TofinoSynthesizer::bf_get_rows_values(const BloomFilter *bf) {
  std::unordered_map<RegisterActionType, std::vector<code_t>> bf_rows_values;

  const std::unordered_map<RegisterActionType, std::vector<code_t>> bf_rows_reg_actions = bf_get_rows_reg_actions(bf);

  for (const auto &[action_type, reg_actions] : bf_rows_reg_actions) {
    for (const code_t &reg_action : reg_actions) {
      const code_t bf_row_value = reg_action + "_value";
      bf_rows_values[action_type].push_back(bf_row_value);
    }
  }

  return bf_rows_values;
}

std::vector<code_t> TofinoSynthesizer::cms_get_hashes_values(const CountMinSketch *cms) {
  std::vector<code_t> hashes;

  for (size_t i = 0; i < cms->height; i++) {
    const code_t &hash      = cms->hashes[i].id;
    const code_t hash_value = hash + "_value";
    hashes.push_back(hash_value);
  }

  return hashes;
}

std::vector<code_t> TofinoSynthesizer::cms_get_hashes_calculators(const CountMinSketch *cms, const EPNode *ep_node) {
  std::vector<code_t> hash_calculators;

  for (size_t i = 0; i < cms->height; i++) {
    const code_t &hash           = cms->hashes[i].id + "_" + std::to_string(ep_node->get_id());
    const code_t hash_calculator = hash + "_calc_" + std::to_string(ep_node->get_id());
    hash_calculators.push_back(hash_calculator);
  }

  return hash_calculators;
}

TofinoSynthesizer::var_t TofinoSynthesizer::bf_get_estimate_value(const BloomFilter *bf) {
  const var_t estimate_var = alloc_var(bf->id + "_estimate", 32, EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(estimate_var);
  return estimate_var;
}

// One bit per row, written by the row actions (which the compiler may place in parallel): bit i is
// row i's cell. The estimate the BDD sees is 1 only when every row hit, so the rows cannot write it
// directly -- a single hit must not count as a match.
TofinoSynthesizer::var_t TofinoSynthesizer::bf_get_row_hits_value(const BloomFilter *bf) {
  assert(bf->height <= 8 && "Row hits are kept in a byte");
  const var_t row_hits_var = alloc_var(bf->id + "_row_hits", 8, EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(row_hits_var);
  return row_hits_var;
}

code_t TofinoSynthesizer::bf_get_all_rows_hit_action(const BloomFilter *bf) { return bf->id + "_all_rows_hit"; }

// Query the rows (each row action sets its bit of row_hits), then reduce: the estimate is 1 iff all
// rows hit.
void TofinoSynthesizer::transpile_bf_query_apply(const BloomFilter *bf, const std::vector<code_t> &row_actions, const var_t &estimate_value) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const var_t row_hits_value = bf_get_row_hits_value(bf);

  ingress_apply.indent();
  ingress_apply << estimate_value.name << " = 0;\n";
  ingress_apply.indent();
  ingress_apply << row_hits_value.name << " = 0;\n";

  for (const code_t &action : row_actions) {
    ingress_apply.indent();
    ingress_apply << action << "();\n";
  }

  const u64 all_rows = (1ULL << bf->height) - 1;
  ingress_apply.indent();
  ingress_apply << "if (" << row_hits_value.name << " == " << Transpiler::transpile_literal(all_rows, 8, true) << ") {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << bf_get_all_rows_hit_action(bf) << "();\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";
}

void TofinoSynthesizer::transpile_cms_hash_calculator_decl(const CountMinSketch *cms, const EPNode *ep_node, const std::vector<var_t> &keys_vars) {
  const std::vector<code_t> hashes_calculators = cms_get_hashes_calculators(cms, ep_node);
  const std::vector<code_t> hashes_values      = cms_get_hashes_values(cms);

  for (size_t i = 0; i < cms->height; i++) {
    const code_t &hash            = cms->hashes[i].id + "_" + std::to_string(ep_node->get_id());
    const code_t &hash_calculator = hashes_calculators[i];
    const code_t &hash_value      = hashes_values[i];

    coder_t hash_calculation_body;

    hash_calculation_body.indent();
    hash_calculation_body << hash_value << " = " << hash << ".get({\n";

    hash_calculation_body.inc();
    for (size_t k = 0; k < keys_vars.size(); k++) {
      hash_calculation_body.indent();
      hash_calculation_body << keys_vars[k].name << (k + 1 < keys_vars.size() ? "," : "") << "\n";
    }
    hash_calculation_body.dec();

    hash_calculation_body.indent();
    hash_calculation_body << "});\n";

    transpile_action_decl(hash_calculator, hash_calculation_body.split_lines());
  }
}

void TofinoSynthesizer::transpile_cms_decl(const CountMinSketch *cms, const EPNode *ep_node) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const std::unordered_map<RegisterActionType, std::vector<code_t>> reg_actions = cms_get_rows_reg_actions(cms);
  const std::unordered_map<RegisterActionType, std::vector<code_t>> actions     = cms_get_rows_actions(cms);
  const std::unordered_map<RegisterActionType, std::vector<code_t>> values      = cms_get_rows_values(cms);
  const std::vector<code_t> hashes_values                                       = cms_get_hashes_values(cms);

  if (!declared_ds.contains(cms->id)) {
    for (size_t i = 0; i < cms->height; i++) {
      const Register &row = cms->rows[i];
      transpile_register_decl(&row);
    }

    ingress << "\n";

    for (size_t i = 0; i < cms->height; i++) {
      const code_t &hash_value = hashes_values[i];
      ingress.indent();
      ingress << Transpiler::type_from_size(cms->hash_size) << " " << hash_value << ";\n";
    }

    ingress << "\n";

    for (size_t i = 0; i < cms->height; i++) {
      const Register &row = cms->rows[i];
      const code_t &hash  = hashes_values[i];

      for (const RegisterActionType &action_type : row.actions) {
        assert(reg_actions.find(action_type) != reg_actions.end());
        assert(actions.find(action_type) != actions.end());
        assert(values.find(action_type) != values.end());

        assert(i < reg_actions.at(action_type).size());
        assert(i < actions.at(action_type).size());
        assert(i < values.at(action_type).size());

        const code_t &reg_action = reg_actions.at(action_type)[i];
        const code_t &action     = actions.at(action_type)[i];
        const code_t &value      = values.at(action_type)[i];

        transpile_register_action_decl(&row, reg_action, action_type);

        if (register_action_types_with_out_value.contains(action_type)) {
          ingress.indent();
          ingress << Transpiler::type_from_size(row.value_size) << " " << value << ";\n";
        }

        coder_t row_action_body;
        row_action_body.indent();

        if (register_action_types_with_out_value.contains(action_type)) {
          row_action_body << value << " = ";
        }
        row_action_body << reg_action << ".execute(" << hash << ");\n";
        transpile_action_decl(action, row_action_body.split_lines());
        ingress << "\n";
      }
    }

    declared_ds.insert(cms->id);
  }

  for (Hash hash : cms->hashes) {
    hash.id = hash.id + "_" + std::to_string(ep_node->get_id());
    transpile_hash_decl(&hash);
  }

  ingress << "\n";
}

std::vector<code_t> TofinoSynthesizer::transpile_bf_decl(const BloomFilter *bf, const EPNode *ep_node, const std::vector<code_t> &key_inputs,
                                                         RegisterActionType action_type) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const std::unordered_map<RegisterActionType, std::vector<code_t>> reg_actions = bf_get_rows_reg_actions(bf);
  const std::unordered_map<RegisterActionType, std::vector<code_t>> actions     = bf_get_rows_actions(bf);
  const std::unordered_map<RegisterActionType, std::vector<code_t>> values      = bf_get_rows_values(bf);
  const var_t estimate_value                                                    = bf_get_estimate_value(bf);
  const var_t row_hits_value                                                    = bf_get_row_hits_value(bf);

  if (!declared_ds.contains(bf->id)) {
    for (size_t i = 0; i < bf->height; i++) {
      transpile_register_decl(&bf->rows[i]);
    }
    ingress << "\n";

    coder_t all_rows_hit_body;
    all_rows_hit_body.indent();
    all_rows_hit_body << estimate_value.name << " = 1;\n";
    transpile_action_decl(bf_get_all_rows_hit_action(bf), all_rows_hit_body.split_lines());
    ingress << "\n";

    declared_ds.insert(bf->id);
  }

  // The site's hash instances, ahead of the actions computing them.
  std::vector<code_t> hash_ids;
  for (Hash hash : bf->hashes) {
    hash.id = hash.id + "_" + std::to_string(ep_node->get_id());
    transpile_hash_decl(&hash);
    hash_ids.push_back(hash.id);
  }
  ingress << "\n";

  assert(reg_actions.contains(action_type) && actions.contains(action_type) && values.contains(action_type));
  std::vector<code_t> site_actions;
  for (size_t i = 0; i < bf->height; i++) {
    const Register &row      = bf->rows[i];
    code_t reg_action        = reg_actions.at(action_type)[i];
    code_t action            = actions.at(action_type)[i];
    code_t value             = values.at(action_type)[i];
    const bool returns_value = register_action_types_with_out_value.contains(action_type);

    if (const auto inputs_it = bf_action_inputs.find(action); inputs_it != bf_action_inputs.end() && inputs_it->second != key_inputs) {
      const code_t site = "_" + std::to_string(ep_node->get_id());
      reg_action += site;
      action += site;
      value += site;
    }
    site_actions.push_back(action);
    if (bf_action_inputs.contains(action)) {
      continue; // Declared at an earlier site, hashing the same inputs.
    }
    bf_action_inputs[action] = key_inputs;

    transpile_register_action_decl(&row, reg_action, action_type);
    if (returns_value) {
      ingress.indent();
      ingress << Transpiler::type_from_size(row.value_size) << " " << value << ";\n";
    }

    coder_t body;
    body.indent();
    if (returns_value) {
      body << value << " = ";
    }
    body << reg_action << ".execute(" << hash_ids[i] << ".get({\n";
    body.inc();
    for (size_t k = 0; k < key_inputs.size(); k++) {
      body.indent();
      body << key_inputs[k] << (k + 1 < key_inputs.size() ? "," : "") << "\n";
    }
    body.dec();
    body.indent();
    body << "}));\n";
    if (returns_value) {
      body.indent();
      body << row_hits_value.get_slice(i, 1).name << " = " << value << "[0:0];\n";
    }
    transpile_action_decl(action, body.split_lines());
    ingress << "\n";
  }
  return site_actions;
}

void TofinoSynthesizer::transpile_cuckoo_hash_table_decl(const CuckooHashTable *cuckoo_hash_table) {
  if (declared_ds.contains(cuckoo_hash_table->id)) {
    return;
  }

  declared_ds.insert(cuckoo_hash_table->id);

  Template cuckoo_hash_table_template(std::filesystem::path(__FILE__).parent_path() / "Templates" / TEMPLATE_CUCKOO_HASH_TABLE_FILENAME,
                                      {
                                          {MARKER_CUCKOO_IDX_WIDTH, 0},
                                          {MARKER_CUCKOO_ENTRIES, 0},
                                          {MARKER_CUCKOO_BLOOM_IDX_WIDTH, 0},
                                          {MARKER_CUCKOO_BLOOM_ENTRIES, 0},
                                          {MARKER_CUCKOO_POLY_1, 0},
                                          {MARKER_CUCKOO_POLY_2, 0},
                                      });

  cuckoo_hash_table_template.get(MARKER_CUCKOO_IDX_WIDTH) << cuckoo_hash_table->cuckoo_index_size;
  cuckoo_hash_table_template.get(MARKER_CUCKOO_ENTRIES) << cuckoo_hash_table->entries_per_cuckoo_table;
  cuckoo_hash_table_template.get(MARKER_CUCKOO_BLOOM_IDX_WIDTH) << cuckoo_hash_table->cuckoo_bloom_index_size;
  cuckoo_hash_table_template.get(MARKER_CUCKOO_BLOOM_ENTRIES) << cuckoo_hash_table->BLOOM_WIDTH;
  // The two tables' polynomials (the third hash is the second table's, recomputed in a later stage).
  cuckoo_hash_table_template.get(MARKER_CUCKOO_POLY_1) << crc_polynomial_args(cuckoo_hash_table->cuckoo_hashes[0].polynomial);
  cuckoo_hash_table_template.get(MARKER_CUCKOO_POLY_2) << crc_polynomial_args(cuckoo_hash_table->cuckoo_hashes[1].polynomial);

  coder_t &control_blocks = get(MARKER_CONTROL_BLOCKS);
  control_blocks << cuckoo_hash_table_template.dump() << "\n";

  coder_t &ingress = get(MARKER_INGRESS_CONTROL);
  ingress.indent();
  ingress << "CuckooHashTable() cuckoo_hash_table;\n";
  ingress.indent();
  ingress << "CuckooHashBloomFilter() cuckoo_bloom_filter;\n";
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CMSIncrement *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID cms_id                             = node->get_cms_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();

  const CountMinSketch *cms = get_tofino_ds<CountMinSketch>(ep, cms_id);

  const std::unordered_map<RegisterActionType, std::vector<code_t>> actions = cms_get_rows_actions(cms);
  const std::vector<code_t> hashes_calculators                              = cms_get_hashes_calculators(cms, ep_node);

  transpile_cms_decl(cms, ep_node);

  std::vector<var_t> keys_vars;
  for (size_t i = 0; i < keys.size(); i++) {
    const std::string key_name = "key_" + std::to_string(keys[i]->getWidth()) + "b_" + std::to_string(i);
    const var_t key_var        = alloc_var(key_name, keys[i], SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    keys_vars.push_back(key_var);

    declare_var_in_ingress_metadata(key_var);

    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  transpile_cms_hash_calculator_decl(cms, ep_node, keys_vars);

  for (const code_t &hash_calc : hashes_calculators) {
    ingress_apply.indent();
    ingress_apply << hash_calc << "();\n";
  }

  assert(actions.find(RegisterActionType::Increment) != actions.end());
  const std::vector<code_t> &increment_actions = actions.at(RegisterActionType::Increment);

  for (const code_t &action : increment_actions) {
    ingress_apply.indent();
    ingress_apply << action << "();\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::BloomFilterSet *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID bf_id                              = node->get_bf_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();

  const BloomFilter *bf = get_tofino_ds<BloomFilter>(ep, bf_id);

  std::vector<code_t> key_inputs;
  for (const klee::ref<klee::Expr> &key : keys) {
    key_inputs.push_back(transpiler.transpile(key));
  }
  const std::vector<code_t> row_actions = transpile_bf_decl(bf, ep_node, key_inputs, RegisterActionType::SetToOne);

  for (const code_t &action : row_actions) {
    ingress_apply.indent();
    ingress_apply << action << "();\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CMSIncAndQuery *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID cms_id                             = node->get_cms_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> min_estimate       = node->get_min_estimate();

  const CountMinSketch *cms = get_tofino_ds<CountMinSketch>(ep, cms_id);

  const std::unordered_map<RegisterActionType, std::vector<code_t>> actions = cms_get_rows_actions(cms);
  const std::unordered_map<RegisterActionType, std::vector<code_t>> values  = cms_get_rows_values(cms);
  const std::vector<code_t> hashes_calculators                              = cms_get_hashes_calculators(cms, ep_node);

  transpile_cms_decl(cms, ep_node);

  std::vector<var_t> keys_vars;
  for (size_t i = 0; i < keys.size(); i++) {
    const std::string key_name = "key_" + std::to_string(keys[i]->getWidth()) + "b_" + std::to_string(i);
    const var_t key_var        = alloc_var(key_name, keys[i], SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    keys_vars.push_back(key_var);

    declare_var_in_ingress_metadata(key_var);

    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  transpile_cms_hash_calculator_decl(cms, ep_node, keys_vars);

  for (const code_t &hash_calc : hashes_calculators) {
    ingress_apply.indent();
    ingress_apply << hash_calc << "();\n";
  }

  assert(actions.find(RegisterActionType::IncrementAndReturnNewValue) != actions.end());
  const std::vector<code_t> &inc_and_query_actions = actions.at(RegisterActionType::IncrementAndReturnNewValue);

  for (const code_t &action : inc_and_query_actions) {
    ingress_apply.indent();
    ingress_apply << action << "();\n";
  }

  assert(values.find(RegisterActionType::IncrementAndReturnNewValue) != values.end());
  const std::vector<code_t> &read_values = values.at(RegisterActionType::IncrementAndReturnNewValue);

  const var_t min_value = alloc_var(cms->id + "_min", min_estimate);
  for (size_t i = 0; i < cms->height; i++) {
    assert(i < read_values.size());
    const code_t &value = read_values[i];

    if (i == 0) {
      min_value.declare(ingress_apply, value);
    } else {
      ingress_apply.indent();
      ingress_apply << min_value.name << " = min(" << min_value.name << ", " << value << ");\n";
    }
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::BloomFilterQueryAndSet *node) {
  const DS_ID bf_id                              = node->get_bf_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> estimate           = node->get_estimate();

  const BloomFilter *bf = get_tofino_ds<BloomFilter>(ep, bf_id);

  std::vector<code_t> key_inputs;
  for (const klee::ref<klee::Expr> &key : keys) {
    key_inputs.push_back(transpiler.transpile(key));
  }
  const std::vector<code_t> row_actions = transpile_bf_decl(bf, ep_node, key_inputs, RegisterActionType::SetToOneAndReturnOldValue);

  const var_t estimate_value = bf_get_estimate_value(bf);
  transpile_bf_query_apply(bf, row_actions, estimate_value);

  ingress_vars.set_var_expr(estimate_value.name, estimate);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CMSQuery *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const DS_ID cms_id                             = node->get_cms_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> min_estimate       = node->get_min_estimate();

  const CountMinSketch *cms = get_tofino_ds<CountMinSketch>(ep, cms_id);

  const std::unordered_map<RegisterActionType, std::vector<code_t>> actions = cms_get_rows_actions(cms);
  const std::unordered_map<RegisterActionType, std::vector<code_t>> values  = cms_get_rows_values(cms);
  const std::vector<code_t> hashes_calculators                              = cms_get_hashes_calculators(cms, ep_node);

  transpile_cms_decl(cms, ep_node);

  std::vector<var_t> keys_vars;
  for (size_t i = 0; i < keys.size(); i++) {
    const std::string key_name = "key_" + std::to_string(keys[i]->getWidth()) + "b_" + std::to_string(i);
    const var_t key_var        = alloc_var(key_name, keys[i], SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    keys_vars.push_back(key_var);

    declare_var_in_ingress_metadata(key_var);

    ingress_apply.indent();
    ingress_apply << key_var.name << " = " << transpiler.transpile(key_var.expr) << ";\n";
  }

  transpile_cms_hash_calculator_decl(cms, ep_node, keys_vars);

  for (const code_t &hash_calc : hashes_calculators) {
    ingress_apply.indent();
    ingress_apply << hash_calc << "();\n";
  }

  assert(actions.find(RegisterActionType::Read) != actions.end());
  const std::vector<code_t> &read_actions = actions.at(RegisterActionType::Read);

  for (const code_t &action : read_actions) {
    ingress_apply.indent();
    ingress_apply << action << "();\n";
  }

  assert(values.find(RegisterActionType::Read) != values.end());
  const std::vector<code_t> &read_values = values.at(RegisterActionType::Read);

  const var_t min_value = alloc_var(cms->id + "_min", min_estimate);
  for (size_t i = 0; i < cms->height; i++) {
    assert(i < read_values.size());
    const code_t &value = read_values[i];

    if (i == 0) {
      min_value.declare(ingress_apply, value);
    } else {
      ingress_apply.indent();
      ingress_apply << min_value.name << " = min(" << min_value.name << ", " << value << ");\n";
    }
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::BloomFilterQuery *node) {
  const DS_ID bf_id                              = node->get_bf_id();
  const std::vector<klee::ref<klee::Expr>> &keys = node->get_keys();
  const klee::ref<klee::Expr> estimate           = node->get_estimate();

  const BloomFilter *bf = get_tofino_ds<BloomFilter>(ep, bf_id);

  std::vector<code_t> key_inputs;
  for (const klee::ref<klee::Expr> &key : keys) {
    key_inputs.push_back(transpiler.transpile(key));
  }
  const std::vector<code_t> row_actions = transpile_bf_decl(bf, ep_node, key_inputs, RegisterActionType::Read);

  const var_t estimate_value = bf_get_estimate_value(bf);
  transpile_bf_query_apply(bf, row_actions, estimate_value);

  ingress_vars.set_var_expr(estimate_value.name, estimate);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::HHTableOutOfBandUpdate *node) {
  // Ignore this one, as this is done out of band (as the name implies).
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CuckooHashTableReadWrite *node) {
  const DS_ID cms_id                            = node->get_cuckoo_hash_table_id();
  klee::ref<klee::Expr> key                     = node->get_key();
  klee::ref<klee::Expr> read_value              = node->get_read_value();
  klee::ref<klee::Expr> write_value             = node->get_write_value();
  klee::ref<klee::Expr> cuckoo_update_condition = node->get_cuckoo_update_condition();
  const symbol_t &cuckoo_success                = node->get_cuckoo_success();

  assert_or_panic(ep_node->get_children().size() == 1, "Expected exactly one child");
  const EPNode *next_ep_node = ep_node->get_children().at(0);

  const CuckooHashTable *cuckoo_hash_table = get_tofino_ds<CuckooHashTable>(ep, cms_id);

  transpile_cuckoo_hash_table_decl(cuckoo_hash_table);

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);
  ingress_apply.indent();
  ingress_apply << "if (!hdr.cuckoo.isValid()) {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << "build_cuckoo_hdr(";
  ingress_apply << transpiler.transpile(key) << ", " << transpiler.transpile(write_value);
  ingress_apply << ");\n";
  ingress_apply.indent();
  ingress_apply << "if (" << transpiler.transpile(cuckoo_update_condition) << ") {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << "hdr.cuckoo.op = cuckoo_ops_t.UPDATE;\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "} else {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << "hdr.cuckoo.op = cuckoo_ops_t.LOOKUP;\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  const var_t success_var = alloc_var(cuckoo_success.name, cuckoo_success.expr, FORCE_BOOL);

  success_var.declare(ingress_apply);

  ingress_apply.indent();
  ingress_apply << "cuckoo_hash_table.apply(meta.time, hdr.cuckoo, " << success_var.name << ");\n";
  ingress_apply.indent();
  ingress_apply << "cuckoo_bloom_filter.apply(hdr.cuckoo, fwd_op);\n";

  alloc_var("hdr.cuckoo.val", read_value, EXACT_NAME);

  ingress_apply.indent();
  ingress_apply << "if (hdr.cuckoo.op != cuckoo_ops_t.DONE) {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << "build_recirc_hdr(CUCKOO_CODE_PATH);\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "} else {\n";
  ingress_apply.inc();

  visit(ep, next_ep_node);

  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  code_template.dbg_code();

  return EPVisitor::Action::skipChildren;
}

code_t TofinoSynthesizer::create_unique_name(const code_t &prefix) {
  if (var_prefix_usage.find(prefix) == var_prefix_usage.end()) {
    var_prefix_usage[prefix] = 0;
  }

  int &counter = var_prefix_usage[prefix];

  coder_t coder;
  coder << prefix << counter;

  counter++;

  return coder.dump();
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::HashObj *node) {
  emit_hash_of_object(ep, ep_node, node->get_hash_id(), node->get_in(), node->get_hash(), node->get_symmetric_pairs());
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Crc32HasherHash *node) {
  emit_hash_of_object(ep, ep_node, node->get_hash_id(), node->get_in(), node->get_hash(), {});
  return EPVisitor::Action::doChildren;
}

// One register action per stage (tofino/experiments/salu-multi-return): the old pair comes back
// from memory and the predicate says which comparisons held; the carried pair is then updated
// outside the action, since a return value sourced differently per branch is not allowed.
EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::VectorIncOrSwap *node) {
  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const klee::ref<klee::Expr> index    = node->get_index();
  const klee::ref<klee::Expr> pair_in  = node->get_pair_in();
  const klee::ref<klee::Expr> pair_out = node->get_pair_out();
  const bits_t key_size                = node->get_key_size();
  const bool evict                     = node->get_evict();

  const VectorRegister *vector_register = get_tofino_ds<VectorRegister>(ep, node->get_id());
  assert(vector_register->regs.size() == 1 && "A pair cell is one register");
  const Register *reg = &vector_register->regs[0];

  transpile_register_decl(reg);
  ingress << "\n";

  // The carried pair, in metadata so the action can read it: the key is the cell's first part, bytes
  // the cell is compared with (memcmp in the NF), the count a number. A previous stage's carried
  // pair is in metadata already and is read from there.
  const klee::ref<klee::Expr> key_in_expr   = solver_toolbox.exprBuilder->Extract(pair_in, 0, key_size);
  const klee::ref<klee::Expr> count_in_expr = solver_toolbox.exprBuilder->Extract(pair_in, key_size, key_size);
  const auto carried_in = [&](const std::string &name, klee::ref<klee::Expr> expr, const code_t &code, alloc_opt_t option) -> var_t {
    if (const std::optional<var_t> held = ingress_vars.get(expr); held && held->name == code && !held->is_header_field) {
      return *held;
    }
    const var_t var = alloc_var(name, expr, IS_INGRESS_METADATA | option);
    declare_var_in_ingress_metadata(var);
    ingress_apply.indent();
    ingress_apply << var.name << " = " << code << ";\n";
    return var;
  };
  const var_t key_in   = carried_in("carried_key", key_in_expr, transpile_bytes(key_in_expr), HOLDS_BYTES);
  const var_t count_in = carried_in("carried_count", count_in_expr, transpiler.transpile(count_in_expr), 0);

  // The stateful ALU reads the two inputs through its two slots on the search bus, each input whole
  // in one container: split across smaller ones it fits neither slot, and the hash bus, the
  // fallback, is too narrow for both (bf-p4c mau/tofino/input_xbar.cpp, setup_stateful_search_bus).
  // The PHV allocation splits them as other fields move ("could not fit within the input crossbar").
  const bits_t input_bits = reg->get_entry_size() / 2;
  declare_container_size(key_in.name, input_bits);
  declare_container_size(count_in.name, input_bits);

  const code_t action_name = build_register_action_name(reg, RegisterActionType::IncOrSwap, ep_node);
  transpile_inc_or_swap_action_decl(reg, action_name, key_in.name, count_in.name, evict);

  // What the action returns: the old pair and the predicate (one-hot over the comparisons).
  const var_t old_key   = alloc_var("old_key", key_size, IS_INGRESS_METADATA);
  const var_t old_count = alloc_var("old_count", key_size, IS_INGRESS_METADATA);
  const var_t predicate = alloc_var("inc_or_swap_predicate", 16, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(old_key);
  declare_var_in_ingress_metadata(old_count);
  declare_var_in_ingress_metadata(predicate);

  // A register .execute() needs an index field of exactly the register's addressing width: the
  // hash unit's output when the hash was computed at that width (emit_hash_of_object), else a
  // cast into a field of its own.
  const bits_t index_bits = register_index_bits(reg->capacity);
  code_t index_code;
  std::optional<var_t> index_field;
  if (index->getKind() == klee::Expr::And && is_constant(index->getKid(1)) &&
      solver_toolbox.value_from_expr(index->getKid(1)) == (1ull << index_bits) - 1) {
    index_field = ingress_vars.get(solver_toolbox.exprBuilder->Extract(index->getKid(0), 0, index_bits));
  }
  // A field of the index width and nothing else: a slice of a wider hash is computed into one.
  if (index_field && index_field->size == index_bits && !index_field->is_header_field &&
      std::regex_match(index_field->name, std::regex("[A-Za-z_][A-Za-z0-9_.]*"))) {
    index_code = index_field->name;
  } else {
    index_code                  = transpile_number(index);
    const code_t index_type_str = TofinoSynthesizer::Transpiler::type_from_size(index_bits);
    const var_t index_var       = alloc_var("inc_or_swap_index", index_bits, IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(index_var);
    ingress_apply.indent();
    ingress_apply << index_var.name << " = (" << index_type_str << ")(" << index_code << ");\n";
    index_code = index_var.name;
  }

  emit_register_execute(old_key.name, action_name, index, index_code, ep_node, {old_count.name, predicate.name});

  // The last stage's carried pair goes nowhere.
  if (!node->get_pair_out_used()) {
    return EPVisitor::Action::doChildren;
  }

  // The carried pair after the stage, bound to the call's output symbol: zeros after a count
  // (predicate bit 1: the keys matched), the old pair after a swap (bit 2 alone: the cell was
  // lighter; an evicting stage swaps on every miss), unchanged when the cell kept its own.
  const klee::ref<klee::Expr> key_out_expr   = solver_toolbox.exprBuilder->Extract(pair_out, 0, key_size);
  const klee::ref<klee::Expr> count_out_expr = solver_toolbox.exprBuilder->Extract(pair_out, key_size, key_size);
  const var_t key_out                        = alloc_var("carried_key", key_out_expr, IS_INGRESS_METADATA | HOLDS_BYTES);
  const var_t count_out                      = alloc_var("carried_count", count_out_expr, IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(key_out);
  declare_var_in_ingress_metadata(count_out);

  ingress_apply.indent();
  ingress_apply << key_out.name << " = " << key_in.name << ";\n";
  ingress_apply.indent();
  ingress_apply << count_out.name << " = " << count_in.name << ";\n";

  ingress_apply.indent();
  ingress_apply << "if (" << predicate.name << " == 2 || " << predicate.name << " == 8) {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << key_out.name << " = 0;\n";
  ingress_apply.indent();
  ingress_apply << count_out.name << " = 0;\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "} else if (" << (evict ? predicate.name + " == 1" : predicate.name + " == 4") << ") {\n";
  ingress_apply.inc();
  ingress_apply.indent();
  ingress_apply << key_out.name << " = " << old_key.name << ";\n";
  ingress_apply.indent();
  ingress_apply << count_out.name << " = " << old_count.name << ";\n";
  ingress_apply.dec();
  ingress_apply.indent();
  ingress_apply << "}\n";

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::transpile_inc_or_swap_action_decl(const Register *reg, const code_t &action_name, const code_t &key_in,
                                                          const code_t &count_in, bool evict) {
  coder_t &ingress = get(MARKER_INGRESS_CONTROL);

  const code_t pair_type  = register_pair_type(reg);
  const code_t half_type  = TofinoSynthesizer::Transpiler::type_from_size(reg->value_size);
  const code_t index_type = TofinoSynthesizer::Transpiler::type_from_size(register_index_bits(reg->capacity));

  ingress.indent();
  ingress << "RegisterAction3<" << pair_type << ", " << index_type << ", " << half_type << ", " << half_type << ", bit<16>>(" << reg->id << ") "
          << action_name << " = {\n";
  ingress.inc();
  ingress.indent();
  ingress << "void apply(inout " << pair_type << " value, out " << half_type << " old_key, out " << half_type
          << " old_count, out bit<16> predicate) {\n";
  ingress.inc();
  ingress.indent();
  ingress << pair_type << " in_value = value;\n";
  ingress.indent();
  ingress << "old_key = in_value.lo;\n";
  ingress.indent();
  ingress << "old_count = in_value.hi;\n";
  ingress.indent();
  ingress << "bool hit = in_value.lo == " << key_in << ";\n";
  if (evict) {
    ingress.indent();
    ingress << "predicate = this.predicate<bit<16>>(hit);\n";
    ingress.indent();
    ingress << "if (hit) {\n";
  } else {
    ingress.indent();
    ingress << "bool lighter = in_value.hi < " << count_in << ";\n";
    ingress.indent();
    ingress << "predicate = this.predicate<bit<16>>(hit, lighter);\n";
    ingress.indent();
    ingress << "if (hit) {\n";
  }
  ingress.inc();
  ingress.indent();
  ingress << "value.hi = in_value.hi + " << count_in << ";\n";
  ingress.dec();
  ingress.indent();
  ingress << (evict ? "} else {\n" : "} else if (lighter) {\n");
  ingress.inc();
  ingress.indent();
  ingress << "value.lo = " << key_in << ";\n";
  ingress.indent();
  ingress << "value.hi = " << count_in << ";\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.dec();
  ingress.indent();
  ingress << "};\n";
}

// A header field's P4 value holds the packet bytes in wire order while the NF read them
// little-endian (the transpiler renders that read as the field): the NF's byte 0 is the field's top
// byte. The pretence is harmless while a field moves whole, and a mask breaks it: `addr & 0xff` is
// the NF's first address byte, which `hdr.addr & 0xff` is not. The two helpers below render such
// an expression for the two ways its result is consumed.
bool TofinoSynthesizer::is_masked_packet_read(klee::ref<klee::Expr> expr) const {
  if (is_constant(expr)) {
    return false;
  }
  if (const std::optional<var_t> var = ingress_vars.get(expr); var && var->is_header_field) {
    return true;
  }
  switch (expr->getKind()) {
  case klee::Expr::And:
  case klee::Expr::Or:
  case klee::Expr::Xor: {
    klee::ref<klee::Expr> lhs = expr->getKid(0);
    klee::ref<klee::Expr> rhs = expr->getKid(1);
    return (is_constant(lhs) && is_masked_packet_read(rhs)) || (is_constant(rhs) && is_masked_packet_read(lhs));
  }
  case klee::Expr::ZExt:
    return is_masked_packet_read(expr->getKid(0));
  case klee::Expr::Extract: {
    const klee::ExtractExpr *extract = llvm::dyn_cast<const klee::ExtractExpr>(expr.get());
    return extract->offset % 8 == 0 && extract->width % 8 == 0 && is_masked_packet_read(expr->getKid(0));
  }
  default:
    return false;
  }
}

// `expr` as bytes in memory order, what a hash input or a key is: the field's bytes are in that
// order already, so a mask over them is the NF's mask byte-swapped.
code_t TofinoSynthesizer::transpile_bytes(klee::ref<klee::Expr> expr) {
  return transpiler.transpile(expr, is_masked_packet_read(expr) ? TRANSPILER_OPT_SWAP_CONST_ENDIANNESS : TRANSPILER_OPT_NO_OPTION);
}

// `expr` as the number the NF computes, where its order matters (it is compared with thresholds).
// A packet field the NF reads as it lies in memory is, to the NF, the field's bytes reversed: its
// most significant byte is the last one on the wire. A field the NF converts to host order first
// is read most significant byte first, and transpiles to the field's own value.
code_t TofinoSynthesizer::transpile_ordered_number(klee::ref<klee::Expr> expr) {
  klee::ref<klee::Expr> field = expr;
  while (field->getKind() == klee::Expr::ZExt) {
    field = field->getKid(0);
  }

  // The byte each piece of a concatenation reads, most significant piece first.
  std::vector<u64> offsets;
  bool plain_read = true;
  for (klee::ref<klee::Expr> rest = field; plain_read;) {
    klee::ref<klee::Expr> piece = rest->getKind() == klee::Expr::Concat ? rest->getKid(0) : rest;
    if (piece->getKind() != klee::Expr::Read || !is_constant(piece->getKid(0)) ||
        llvm::dyn_cast<klee::ReadExpr>(piece.get())->updates.root->name != "packet_chunks") {
      plain_read = false;
      break;
    }
    offsets.push_back(solver_toolbox.value_from_expr(piece->getKid(0)));
    if (rest->getKind() != klee::Expr::Concat) {
      break;
    }
    rest = rest->getKid(1);
  }

  const bits_t width      = field->getWidth();
  const bool memory_order = plain_read && offsets.size() > 1 && offsets.front() > offsets.back();
  if (!memory_order || (width != 16 && width != 32)) {
    return transpiler.transpile(expr);
  }

  const code_t reversed = "bswap" + std::to_string(width) + "(" + transpiler.transpile(field) + ")";
  return width == expr->getWidth() ? reversed : "(" + Transpiler::type_from_size(expr->getWidth()) + ")(" + reversed + ")";
}

namespace {

// The shift, when `expr` is the 64-bit clock shifted right by a constant.
std::optional<u64> clock_shift_of(klee::ref<klee::Expr> expr, const symbol_t &time) {
  if (expr->getKind() != klee::Expr::LShr || !is_constant(expr->getKid(1))) {
    return {};
  }
  klee::ref<klee::Expr> shifted = expr->getKid(0);
  if (shifted->getWidth() != time.expr->getWidth() || !solver_toolbox.are_exprs_always_equal(shifted, time.expr)) {
    return {};
  }
  return solver_toolbox.value_from_expr(expr->getKid(1));
}

bool reads_clock_below_its_kept_bits(klee::ref<klee::Expr> expr, const symbol_t &time) {
  if (expr.isNull()) {
    return false;
  }
  if (const std::optional<u64> shift = clock_shift_of(expr, time)) {
    return *shift < 16;
  }
  for (unsigned i = 0; i < expr->getNumKids(); i++) {
    if (reads_clock_below_its_kept_bits(expr->getKid(i), time)) {
      return true;
    }
  }
  return false;
}

} // namespace

// Whether the NF reads its clock finer than the data plane keeps it.
bool TofinoSynthesizer::bdd_reads_fine_clock(const BDD *bdd) {
  const symbol_t time = bdd->get_time();
  bool found          = false;
  bdd->get_root()->visit_nodes([&](const BDDNode *node) {
    if (node->get_type() == BDDNodeType::Call) {
      const call_t &call = dynamic_cast<const Call *>(node)->get_call();
      for (const auto &[name, arg] : call.args) {
        found |= reads_clock_below_its_kept_bits(arg.expr, time) || reads_clock_below_its_kept_bits(arg.in, time) ||
                 reads_clock_below_its_kept_bits(arg.out, time);
      }
      // An arithmetic call takes the clock and the shift apart, as two arguments.
      if (LibBDD::is_unrolled_op(call)) {
        found |= reads_clock_below_its_kept_bits(LibBDD::unrolled_op_value(call), time);
      }
    } else if (node->get_type() == BDDNodeType::Branch) {
      found |= reads_clock_below_its_kept_bits(dynamic_cast<const LibBDD::Branch *>(node)->get_condition(), time);
    }
    return found ? BDDNodeVisitAction::Stop : BDDNodeVisitAction::Continue;
  });
  return found;
}

// The clock is 48 bits, `time` its top 32 and `time_low` the 16 below; this is `width` bits of it
// from bit `shift` up.
code_t TofinoSynthesizer::fine_clock_code(u64 shift, bits_t width) const {
  assert(fine_clock && "The program does not carry the low bits of the clock");
  assert(shift < 48 && "The clock has 48 bits");

  const code_t time = in_egress ? EGRESS_TIME : "meta.time";
  const code_t low  = in_egress ? EGRESS_TIME_LOW : "meta.time_low";

  const bits_t taken = std::min<bits_t>(width, 48 - shift);
  const bits_t top   = taken + shift - 1;

  code_t code;
  if (top < 16) {
    code = low + "[" + std::to_string(top) + ":" + std::to_string(shift) + "]";
  } else if (shift >= 16) {
    code = time + "[" + std::to_string(top - 16) + ":" + std::to_string(shift - 16) + "]";
  } else {
    code = time + "[" + std::to_string(top - 16) + ":0] ++ " + low + "[15:" + std::to_string(shift) + "]";
  }

  return taken == width ? "(" + code + ")" : "(" + Transpiler::type_from_size(width) + ")(" + code + ")";
}

// The clock shifted right by less than 16, or any slice of that.
std::optional<code_t> TofinoSynthesizer::transpile_fine_clock(klee::ref<klee::Expr> expr) const {
  if (!fine_clock) {
    return {};
  }

  bits_t offset                    = 0;
  klee::ref<klee::Expr> shift_expr = expr;
  while (shift_expr->getKind() == klee::Expr::Extract) {
    offset += llvm::dyn_cast<klee::ExtractExpr>(shift_expr.get())->offset;
    shift_expr = shift_expr->getKid(0);
  }

  const std::optional<u64> shift = clock_shift_of(shift_expr, target_ep->get_bdd()->get_time());
  if (!shift || *shift >= 16 || *shift + offset >= 48) {
    return {};
  }

  return fine_clock_code(*shift + offset, expr->getWidth());
}

// `expr` as the number the NF computes, what every register index is: the low bytes of a field,
// masked, are the field's top bytes on the wire, and the number they make reads them upwards from
// the top (`addr & 0xffff` is `hdr.addr[23:16] ++ hdr.addr[31:24]`), at the expression's width
// like any other rendering. Only the field as the NF reads it, in memory order: a read the NF
// byte-swaps into network order (`ntohl(addr) & 0xffff`) is the field as it is on the wire, its low
// bytes the field's low bits. Anything else transpiles as it is, a whole field included: its value
// is the NF's byte-swapped, a bijection the NFs that index with one live with.
code_t TofinoSynthesizer::transpile_number(klee::ref<klee::Expr> expr) {
  if (expr->getKind() != klee::Expr::And) {
    return transpiler.transpile(expr);
  }
  klee::ref<klee::Expr> field = expr->getKid(0);
  klee::ref<klee::Expr> mask  = expr->getKid(1);
  if (is_constant(field)) {
    std::swap(field, mask);
  }
  const std::optional<var_t> var = ingress_vars.get_exact_hdr(field);
  if (!is_constant(mask) || !var) {
    return transpiler.transpile(expr);
  }
  const bits_t width   = field->getWidth();
  const u64 mask_value = solver_toolbox.value_from_expr(mask);
  bytes_t low_bytes    = 0;
  for (bytes_t k = 1; k < width / 8; k++) {
    if (mask_value == (1ull << (8 * k)) - 1) {
      low_bytes = k;
    }
  }
  if (low_bytes == 0) {
    return transpiler.transpile(expr);
  }
  coder_t code;
  code << "(" << Transpiler::type_from_size(width) << ")(";
  for (bytes_t byte = low_bytes; byte-- > 0;) {
    if (byte != low_bytes - 1) {
      code << " ++ ";
    }
    code << var->name << "[" << (width - 8 * byte - 1) << ":" << (width - 8 * byte - 8) << "]";
  }
  code << ")";
  return code.dump();
}

void TofinoSynthesizer::emit_hash_of_object(const EP *ep, const EPNode *ep_node, DS_ID hash_id, klee::ref<klee::Expr> in,
                                            klee::ref<klee::Expr> hash_r, const std::vector<LibBDD::symmetric_pair_t> &symmetric_pairs) {
  const Hash *hash = get_tofino_ds<Hash>(ep, hash_id);

  // The hash runs over the object's bytes in memory order. KLEE reads an object of several fields
  // as one value whose high part is the field at the higher address (a struct {src, dst} of two
  // 32-bit addresses is dst ++ src as a 64-bit value), so a concat is fed to the hash lowest part
  // first: each part is a field holding its bytes in memory order already, the parts follow each
  // other in the object's. Hashed as the value, dst ++ src, the estimators collided on
  // other flows than the NF's and the counts diverged at the first collision.
  std::vector<klee::ref<klee::Expr>> parts; // Highest part first.
  const std::function<void(klee::ref<klee::Expr>)> flatten = [&](klee::ref<klee::Expr> expr) {
    if (expr->getKind() == klee::Expr::Concat) {
      flatten(expr->getKid(0));
      flatten(expr->getKid(1));
    } else {
      parts.push_back(expr);
    }
  };

  // A symmetric pair's fields are inputs of their own, each a whole field (bf-p4c's @symmetric
  // names fields): the object is cut at their bytes, and the rest flattened as above.
  std::set<bytes_t> paired_offsets;
  std::unordered_map<bytes_t, bytes_t> paired_size;
  for (const LibBDD::symmetric_pair_t &pair : symmetric_pairs) {
    for (const bytes_t offset : {pair.offset_a, pair.offset_b}) {
      paired_offsets.insert(offset);
      paired_size[offset] = pair.size;
    }
  }
  if (paired_offsets.empty()) {
    flatten(in);
  } else {
    const bytes_t object_bytes = in->getWidth() / 8;
    const auto bytes_of        = [&in](bytes_t offset, bytes_t size) { return solver_toolbox.exprBuilder->Extract(in, offset * 8, size * 8); };
    // Highest address first, as `parts` keeps them.
    std::vector<std::pair<bytes_t, bytes_t>> ranges;
    for (bytes_t offset = 0; offset < object_bytes;) {
      if (paired_offsets.contains(offset)) {
        ranges.emplace_back(offset, paired_size.at(offset));
        offset += paired_size.at(offset);
        continue;
      }
      const auto next   = paired_offsets.upper_bound(offset);
      const bytes_t end = next == paired_offsets.end() ? object_bytes : *next;
      ranges.emplace_back(offset, end - offset);
      offset = end;
    }
    for (auto it = ranges.rbegin(); it != ranges.rend(); ++it) {
      if (paired_offsets.contains(it->first)) {
        parts.push_back(bytes_of(it->first, it->second));
      } else {
        flatten(bytes_of(it->first, it->second));
      }
    }
  }

  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  // The input computations and the calculation: what goes ahead of the Ifs the hash runs ahead of
  // (plan_early_lookups), if any.
  std::vector<code_t> statements;
  const auto flush = [&]() {
    if (const auto early = early_lookups.find(ep_node); early != early_lookups.end()) {
      add_early_lookup(early->second, statements);
      return;
    }
    for (const code_t &statement : statements) {
      ingress_apply.indent();
      ingress_apply << statement << "\n";
    }
  };

  // The hash action's table has no key, so the action may carry no action data: an input that is
  // not a field (a masked address, say) is computed into metadata first and the field hashed.
  std::vector<code_t> hash_inputs;
  std::unordered_map<bytes_t, code_t> paired_inputs; // By the field's offset in the object.
  bytes_t part_offset = 0;
  for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
    const bytes_t offset = part_offset;
    part_offset += (*it)->getWidth() / 8;
    const bool paired  = paired_offsets.contains(offset) && paired_size.at(offset) * 8 == (*it)->getWidth();
    const code_t input = transpile_bytes(*it);
    const bool field   = input.rfind("hdr.", 0) == 0 || input.rfind("meta.", 0) == 0;
    const bool whole   = field && input.find('[') == code_t::npos;
    if (paired ? whole : field) {
      hash_inputs.push_back(input);
      if (paired) {
        paired_inputs[offset] = input;
      }
      continue;
    }
    const var_t input_var = alloc_var(hash_id + "_in", *it, IS_INGRESS_METADATA | HOLDS_BYTES);
    declare_var_in_ingress_metadata(input_var);
    statements.push_back(input_var.name + " = " + input + ";");
    hash_inputs.push_back(input_var.name);
    if (paired) {
      paired_inputs[offset] = input_var.name;
    }
  }

  std::vector<std::pair<code_t, code_t>> symmetric;
  for (const LibBDD::symmetric_pair_t &pair : symmetric_pairs) {
    symmetric.emplace_back(paired_inputs.at(pair.offset_a), paired_inputs.at(pair.offset_b));
  }
  transpile_hash_decl(hash, symmetric);

  code_t hash_calculator;
  code_t hash_value;

  // A hash computed at its index width (see Crc32HasherHash's used_hash_width) is written by the
  // hash unit straight into the field the register is executed with: the index expression, the
  // hash masked to that width, is bound to it, so the register reads it without a stage of its own.
  if (hash->size < hash_r->getWidth()) {
    const klee::ref<klee::Expr> low_bits = solver_toolbox.exprBuilder->Extract(hash_r, 0, hash->size);
    const var_t index_var                = alloc_var(hash_id + "_value", low_bits, IS_INGRESS_METADATA | EXACT_NAME);
    declare_var_in_ingress_metadata(index_var);

    // The hash itself is those bits and nothing more, as nothing reads it but through the mask: a
    // punt between it and the register ships it to the controller widened back to its width.
    var_t whole_hash(index_var.name, hash_r, hash->size, false, false, false);
    ingress_vars.insert_back(whole_hash, /*allow_duplicates=*/true);
    hash_value = index_var.name;
    transpile_hash_calculation(hash, hash_inputs, hash_calculator, hash_value, true);

    statements.push_back(hash_calculator + "();");
    flush();
    return;
  }

  transpile_hash_calculation(hash, hash_inputs, hash_calculator, hash_value);

  statements.push_back(hash_calculator + "();");
  flush();

  // Declared where the NF computes the hash: the value it copies is declared at control scope, so
  // a calculation that went ahead is visible here.
  const var_t hash_var = alloc_var("hll_hash", hash_r);
  hash_var.declare(ingress_apply, hash_value);
  control_scope_source[hash_var.name] = hash_value;
}

void TofinoSynthesizer::emit_compute_table(const EP *ep, DS_ID table_id, klee::ref<klee::Expr> in, klee::ref<klee::Expr> out) {
  const Table *table = get_tofino_ds<Table>(ep, table_id);

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const var_t key_var = alloc_var(table_id + "_key", in, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(key_var);

  const var_t out_var = alloc_var(table_id + "_out", out, EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(out_var);

  if (declared_ds.find(table_id) == declared_ds.end()) {
    declared_ds.insert(table_id);

    const code_t action_name = table_id + "_get_value";
    const bits_t key_w       = in->getWidth();
    const bool ternary       = (table->match == TableMatch::Ternary);

    ingress.indent();
    ingress << "action " << action_name << "(" << Transpiler::type_from_size(out->getWidth()) << " v) {\n";
    ingress.inc();
    ingress.indent();
    ingress << out_var.name << " = v;\n";
    ingress.dec();
    ingress.indent();
    ingress << "}\n";

    ingress.indent();
    ingress << "table " << table_id << " {\n";
    ingress.inc();

    ingress.indent();
    ingress << "key = { " << key_var.name << ": " << (ternary ? "ternary" : "exact") << "; }\n";

    ingress.indent();
    ingress << "actions = { " << action_name << "; }\n";

    ingress.indent();
    ingress << "size = " << table->capacity << ";\n";

    ingress.indent();
    ingress << "default_action = " << action_name << "(0);\n";

    // Const entries computed from the math function (ctz/ffs/power_of_two) or from
    // the profiler-observed values (ln).
    if (!table->const_entries.empty()) {
      ingress.indent();
      ingress << "const entries = {\n";
      ingress.inc();
      for (const table_entry_t &e : table->const_entries) {
        ingress.indent();
        if (ternary) {
          ingress << key_w << "w" << e.key << " &&& " << key_w << "w" << e.mask << " : " << action_name << "(" << e.value << ");\n";
        } else {
          ingress << key_w << "w" << e.key << " : " << action_name << "(" << e.value << ");\n";
        }
      }
      ingress.dec();
      ingress.indent();
      ingress << "}\n";
    }

    ingress.dec();
    ingress.indent();
    ingress << "}\n";
    ingress << "\n";
  }

  // A narrower field widened and then shifted right by a constant is the field's high bits:
  // bf-p4c dies on the shift of the widened field ("Operand (0 ++ field)[31:16] of instruction
  // shru ... must be a PHV").
  code_t key_code = transpiler.transpile(in);
  if (in->getKind() == klee::Expr::LShr && is_constant(in->getKid(1))) {
    klee::ref<klee::Expr> field = in->getKid(0);
    while (field->getKind() == klee::Expr::ZExt) {
      field = field->getKid(0);
    }
    const u64 shift         = solver_toolbox.value_from_expr(in->getKid(1));
    const code_t field_code = transpiler.transpile(field);
    if (field->getWidth() < in->getWidth() && shift > 0 && shift < field->getWidth() &&
        std::regex_match(field_code, std::regex("[A-Za-z_][A-Za-z0-9_.]*"))) {
      key_code = "(" + Transpiler::type_from_size(in->getWidth()) + ")" + field_code + "[" + std::to_string(field->getWidth() - 1) + ":" +
                 std::to_string(shift) + "]";
    }
  }

  ingress_apply.indent();
  ingress_apply << key_var.name << " = " << key_code << ";\n";

  ingress_apply.indent();
  ingress_apply << table_id << ".apply();\n";
}

// The NF compares numbers; where one is a packet field it reads raw, the number is the field's
// bytes reversed, and it is loaded into a field of its own first: the comparison takes fields.
EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::MinMax *node) {
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const code_t id = std::string(node->get_is_min() ? "min_" : "max_") + std::to_string(node->get_node()->get_id());

  // Compared at the width the values take: bf-p4c finds no containers for a 32-bit minimum of
  // two zero-extended 16-bit values whose result is then read a byte at a time
  // (tofino/experiments/min-max).
  const bits_t out_bits = node->get_out()->getWidth();
  const bits_t bits     = MinMax::comparison_bits(node->get_a(), node->get_b(), node->get_out());
  const bool narrowed   = bits < out_bits;

  // The ALU compares whole containers, and bf-p4c constrains a min/max operand as it does an
  // add's (no split), not as a shift's (exact containers): a narrower operand in a wider
  // container is compared with whatever the rest of the container holds
  // (tofino/experiments/min-max-model). So below 32 bits an operand is metadata in a container of
  // exactly its width.
  const auto sized_container = [&](const code_t &field) { declare_container_size(field, bits); };
  std::vector<code_t> loads;
  const auto operand = [&](klee::ref<klee::Expr> value, const code_t &suffix) -> code_t {
    if (narrowed) {
      // Undo the widening itself where there is one, so that what is left is still the packet
      // field transpile_ordered_number knows the byte order of.
      while (value->getKind() == klee::Expr::ZExt && value->getKid(0)->getWidth() >= bits) {
        value = value->getKid(0);
      }
      if (value->getWidth() > bits) {
        value = klee::ExtractExpr::create(value, 0, bits);
      }
    }
    const code_t code = transpile_ordered_number(value);
    if (std::regex_match(code, std::regex("[A-Za-z_][A-Za-z0-9_.]*"))) {
      if (bits >= 32) {
        return code;
      }
      const std::optional<var_t> held = ingress_vars.get(value);
      if (held && held->name == code && code.rfind("meta.", 0) == 0 && held->size == bits) {
        sized_container(code);
        return code;
      }
    }
    const var_t field = alloc_var(id + suffix, value->getWidth(), SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(field);
    if (bits < 32) {
      sized_container(field.name);
    }
    loads.push_back(field.name + " = " + code + ";");
    return field.name;
  };

  const code_t a = operand(node->get_a(), "_a");
  const code_t b = operand(node->get_b(), "_b");

  if (!loads.empty()) {
    transpile_action_decl(id + "_load", loads);
    ingress_apply.indent();
    ingress_apply << id << "_load();\n";
  }

  const var_t out_var = alloc_var(id, node->get_out(), EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(out_var);

  code_t result = out_var.name;
  if (narrowed) {
    const var_t narrow = alloc_var(id + "_narrow", bits, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
    declare_var_in_ingress_metadata(narrow);
    result = narrow.name;
  }

  transpile_action_decl(id + "_compute", {result + " = " + (node->get_is_min() ? "min" : "max") + "(" + a + ", " + b + ");"});
  ingress_apply.indent();
  ingress_apply << id << "_compute();\n";

  if (narrowed) {
    transpile_action_decl(id + "_widen", {out_var.name + " = (" + Transpiler::type_from_size(out_bits) + ")" + result + ";"});
    ingress_apply.indent();
    ingress_apply << id << "_widen();\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ApproximateSquare *node) {
  emit_compute_table(ep, node->get_table_id(), node->get_in(), node->get_out());
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::CountTrailingZeros *node) {
  emit_compute_table(ep, node->get_table_id(), node->get_in(), node->get_out());
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::FindFirstSetBit *node) {
  emit_compute_table(ep, node->get_table_id(), node->get_in(), node->get_out());
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::PowerOfTwo *node) {
  emit_compute_table(ep, node->get_table_id(), node->get_in(), node->get_out());
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Ln *node) {
  emit_compute_table(ep, node->get_table_id(), node->get_in(), node->get_out());
  return EPVisitor::Action::doChildren;
}

// An unrolled arithmetic operation: a keyless table whose only action computes the value into
// metadata, so the P4 carries the same one-stage step the placer charged for it.
EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::ArithmeticOp *node) {
  emit_compute_run(ep, ep_node);
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::RotateLeft *node) {
  emit_compute_run(ep, ep_node);
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::RotateLeftShifts *node) {
  emit_compute_run(ep, ep_node);
  return EPVisitor::Action::doChildren;
}

std::vector<const EPNode *> TofinoSynthesizer::compute_run_steps(const EPNode *first) const {
  std::vector<const EPNode *> steps;
  for (const EPNode *ep_node = first; ep_node && ep_node->get_module();) {
    const Module *module = ep_node->get_module();
    if (TofinoModuleFactory::is_compute_module(module)) {
      steps.push_back(ep_node);
    } else if (TofinoModuleFactory::is_run_transparent(module->get_type())) {
      // Transparent: nothing in the data plane, and no break in the run, as in the search.
    } else if (module->get_type() == ModuleType::Tofino_If && !dynamic_cast<const Tofino::If *>(module)->get_materialized_operands().empty()) {
      steps.push_back(ep_node);
      break;
    } else {
      break;
    }
    const std::vector<EPNode *> &children = ep_node->get_children();
    if (children.size() != 1) {
      break;
    }
    ep_node = children[0];
  }
  return steps;
}

std::vector<code_t> TofinoSynthesizer::action_calls(const code_t &name, const std::vector<compute_op_t> &ops) const {
  size_t hash_ops  = 0;
  bool action_data = false;
  for (const compute_op_t &op : ops) {
    hash_ops += op.in_hash ? 1 : 0;
    action_data |= carries_action_data(op);
  }
  std::vector<code_t> calls{name + "();"};
  for (size_t i = 1; i < hash_ops; i++) {
    calls.push_back(name + "_h" + std::to_string(i) + "();");
  }
  if (hash_ops > 0 && action_data) {
    calls.push_back(name + "_k();");
  }
  return calls;
}

std::vector<code_t> TofinoSynthesizer::compute_action_calls(const TofinoContext *tofino_ctx, const DS_ID &action_id) const {
  const Tofino::ComputeAction *action = dynamic_cast<const Tofino::ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action_id));
  assert(action && "Compute step placed outside a ComputeAction");
  return action_calls(action_id, action->ops);
}

void TofinoSynthesizer::declare_compute_action(coder_t &coder, const code_t &name, const std::vector<compute_op_t> &ops,
                                               const std::unordered_map<std::string, action_statement_t> &statements) const {
  // bf-p4c allows 32 bits through a table's immediate pathway, which is one 32-bit @in_hash op; a
  // second one in the same action is "the number of bits required to go through the immediate
  // pathway 64 ... is greater than the available bits 32".
  // Keep the first here and give each of the rest an action of its own,
  // invoked straight after: the statements in an action are independent by construction, so
  // moving one to the next stage cannot change what it reads.
  // Likewise, an action computing in the hash unit carries no action data (carries_action_data):
  // its statements with a wide constant go to a `_k` companion.
  // Split by the ops, not the statements there are, so the companions are the ones action_calls
  // derives from the ops.
  std::vector<const compute_op_t *> kept;
  std::vector<const compute_op_t *> spilled;
  std::vector<const compute_op_t *> constants;
  bool hash_taken = false;
  bool has_hash   = false;
  for (const compute_op_t &op : ops) {
    has_hash |= op.in_hash;
  }
  for (const compute_op_t &op : ops) {
    if (op.in_hash && hash_taken) {
      spilled.push_back(&op);
    } else if (has_hash && !op.in_hash && carries_action_data(op)) {
      constants.push_back(&op);
    } else {
      hash_taken |= op.in_hash;
      kept.push_back(&op);
    }
  }
  const auto declare = [&](const code_t &action_name, const std::vector<const compute_op_t *> &body) {
    coder.indent();
    coder << "action " << action_name << "() {\n";
    coder.inc();
    for (const compute_op_t *op : body) {
      const auto statement_it = statements.find(op->id);
      if (statement_it == statements.end()) {
        continue; // A value held elsewhere already: nothing to compute.
      }
      // An action is declared at control scope, where a variable of the apply block does not
      // exist: it reads the control-scope value that variable copies.
      code_t statement = statement_it->second.statement;
      for (const auto &[apply_local, source] : control_scope_source) {
        statement = std::regex_replace(statement, std::regex("\\b" + apply_local + "\\b"), source);
      }
      coder.indent();
      if (statement_it->second.in_hash) {
        coder << "@in_hash { " << statement << " }\n";
      } else {
        coder << statement << "\n";
      }
    }
    coder.dec();
    coder.indent();
    coder << "}\n";
    coder << "\n";
  };
  declare(name, kept);
  for (size_t i = 0; i < spilled.size(); i++) {
    declare(name + "_h" + std::to_string(i + 1), {spilled[i]});
  }
  if (has_hash && !constants.empty()) {
    declare(name + "_k", constants);
  }
}

void TofinoSynthesizer::emit_action_variants(const TofinoContext *tofino_ctx) {
  for (const auto &[action_id, parts] : action_variants) {
    const Tofino::ComputeAction *action = dynamic_cast<const Tofino::ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action_id));
    assert(action && "Compute step placed outside a ComputeAction");
    const auto statements_it = action_statements.find(action_id);
    if (statements_it == action_statements.end()) {
      if (calls_before_declaration.contains(action_id)) {
        continue; // Its path never came: folded, and the calls go at the output.
      }
      panic("The action %s is called in part by a path, but no path declared it", action_id.c_str());
    }
    coder_t &control = code_template.get(action_in_egress.at(action_id) ? MARKER_EGRESS_CONTROL : MARKER_INGRESS_CONTROL);
    for (size_t k = 0; k < parts.size(); k++) {
      std::vector<compute_op_t> ops;
      for (const compute_op_t &op : action->ops) {
        if (std::find(parts[k].begin(), parts[k].end(), op.id) != parts[k].end()) {
          ops.push_back(op);
        }
      }
      declare_compute_action(control, action_id + "_v" + std::to_string(k), ops, statements_it->second);
    }
  }
}

void TofinoSynthesizer::plan_shared_runs(const EP *ep) {
  using compute_operand_t         = TofinoModuleFactory::compute_operand_t;
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();

  // A site: a compute run, by its first step, with the actions of its own ops, the actions of
  // other paths' ops it calls, and the pass it runs in (the cut it starts at; none for the first).
  struct site_t {
    const EPNode *first;
    const EPNode *cut;
    bool egress;
    std::vector<DS_ID> own;
    std::vector<DS_ID> reused;
    std::unordered_map<DS_ID, std::unordered_set<std::string>> reused_ops; // By reused action: the original ops this site runs.
  };
  std::vector<site_t> sites;
  std::unordered_map<const EPNode *, size_t> site_of;
  std::unordered_set<const EPNode *> in_a_run;
  std::vector<std::vector<size_t>> paths; // The sites on each root-to-leaf path, in order.

  const auto push_unique = [](std::vector<DS_ID> &ids, const DS_ID &id) {
    if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
      ids.push_back(id);
    }
  };
  const auto classify = [&](site_t &site, const std::string &op_id, const DS_ID &action) {
    const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id);
    if (reuse && tofino_ctx->is_own_path_reuse(op_id)) {
      return; // Names a value its path computed already: it calls nothing, here or in any other gress.
    }
    if (reuse) {
      push_unique(site.reused, reuse->action);
      site.reused_ops[reuse->action].insert(reuse->op.id);
    } else {
      push_unique(site.own, action);
    }
  };
  const auto classify_operands = [&](site_t &site, const std::vector<compute_operand_t> &operands) {
    for (const compute_operand_t &operand : operands) {
      classify(site, operand.op_id, operand.action_id);
    }
  };
  const auto new_site = [&](const EPNode *first, const EPNode *cut, bool egress) {
    site_t site{first, cut, egress, {}, {}, {}};
    for (const EPNode *step : compute_run_steps(first)) {
      in_a_run.insert(step);
      const Module *module = step->get_module();
      switch (module->get_type()) {
      case ModuleType::Tofino_ArithmeticOp: {
        const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
        classify(site, op->get_op_id(), op->get_action_id());
        classify_operands(site, op->get_operands());
      } break;
      case ModuleType::Tofino_RotateLeft: {
        const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
        classify(site, rot->get_op_id(), rot->get_action_id());
        classify_operands(site, rot->get_operands());
      } break;
      case ModuleType::Tofino_RotateLeftShifts: {
        const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
        classify(site, rot->get_shl_op_id(), rot->get_shl_action_id());
        classify(site, rot->get_shr_op_id(), rot->get_shr_action_id());
        classify(site, rot->get_or_op_id(), rot->get_or_action_id());
        classify_operands(site, rot->get_operands());
      } break;
      case ModuleType::Tofino_If: {
        classify_operands(site, dynamic_cast<const Tofino::If *>(module)->get_materialized_operands());
      } break;
      default:
        break;
      }
    }
    site_of[first] = sites.size();
    sites.push_back(site);
  };

  std::function<void(const EPNode *, const EPNode *, bool, std::vector<size_t>)> walk = [&](const EPNode *node, const EPNode *cut, bool egress,
                                                                                            std::vector<size_t> on_path) {
    while (node) {
      if (const Module *module = node->get_module()) {
        switch (module->get_type()) {
        case ModuleType::Tofino_Recirculate:
          cut    = node;
          egress = false;
          break;
        case ModuleType::Tofino_SendToEgress:
          cut    = node;
          egress = true;
          break;
        default:
          if (TofinoModuleFactory::is_compute_module(module) && !in_a_run.contains(node)) {
            new_site(node, cut, egress);
          }
          if (auto it = site_of.find(node); it != site_of.end()) {
            on_path.push_back(it->second);
          }
          break;
        }
      }
      const std::vector<EPNode *> &children = node->get_children();
      if (children.empty()) {
        paths.push_back(on_path);
        return;
      }
      if (children.size() > 1) {
        for (const EPNode *child : children) {
          walk(child, cut, egress, on_path);
        }
        return;
      }
      node = children[0];
    }
  };
  walk(ep->get_root(), nullptr, false, {});

  // A run: those of a site's own actions that another path of the same pass calls too (the reused
  // actions of that path's sites cover them). Grouped by the actions, so a chain several paths
  // share is one run.
  struct group_t {
    std::vector<DS_ID> actions;
    std::set<size_t> site_ids;
  };
  std::map<std::vector<DS_ID>, group_t> groups;
  // Actions some site of another pass calls: the runs across passes below take them, with every
  // site calling them in their own pass too.
  std::unordered_set<DS_ID> called_across_passes;
  for (const site_t &X : sites) {
    for (const site_t &Y : sites) {
      if (Y.egress != X.egress || Y.cut == X.cut) {
        continue;
      }
      for (const DS_ID &action : Y.reused) {
        if (std::find(X.own.begin(), X.own.end(), action) != X.own.end()) {
          called_across_passes.insert(action);
        }
      }
    }
  }
  for (size_t x = 0; x < sites.size(); x++) {
    const site_t &X = sites[x];
    if (X.own.empty() || std::any_of(X.own.begin(), X.own.end(), [&](const DS_ID &action) { return called_across_passes.contains(action); })) {
      continue;
    }
    for (const std::vector<size_t> &path : paths) {
      if (std::find(path.begin(), path.end(), x) != path.end()) {
        continue;
      }
      std::unordered_set<DS_ID> covered;
      std::vector<size_t> callers;
      for (const size_t y : path) {
        const site_t &Y = sites[y];
        if (Y.egress != X.egress || (!X.egress && Y.cut != X.cut)) {
          continue;
        }
        bool calls = false;
        for (const DS_ID &action : Y.reused) {
          if (std::find(X.own.begin(), X.own.end(), action) != X.own.end()) {
            covered.insert(action);
            calls = true;
          }
        }
        if (calls) {
          callers.push_back(y);
        }
      }
      // The actions other paths call too; the site keeps calling the rest itself (where the run's
      // calls go is checked against those: shared_run_place).
      if (covered.empty()) {
        continue;
      }
      std::vector<DS_ID> shared;
      for (const DS_ID &action : X.own) {
        if (covered.contains(action)) {
          shared.push_back(action);
        }
      }
      std::vector<DS_ID> key = shared;
      std::sort(key.begin(), key.end());
      group_t &group = groups[key];
      group.actions  = shared;
      group.site_ids.insert(x);
      group.site_ids.insert(callers.begin(), callers.end());
    }
  }

  // The If the sites diverge at: the deepest ancestor they all have.
  const auto join_of = [](const std::set<const EPNode *> &nodes) -> const EPNode * {
    std::unordered_map<const EPNode *, size_t> shared;
    for (const EPNode *node : nodes) {
      for (const EPNode *ancestor = node->get_prev(); ancestor; ancestor = ancestor->get_prev()) {
        shared[ancestor]++;
      }
    }
    for (const EPNode *ancestor = (*nodes.begin())->get_prev(); ancestor; ancestor = ancestor->get_prev()) {
      if (shared[ancestor] == nodes.size()) {
        return ancestor;
      }
    }
    return nullptr;
  };
  // Whether nothing branches between a site and the cut its block starts at.
  const auto at_block_top = [](const site_t &site) -> bool {
    for (const EPNode *ancestor = site.first->get_prev(); ancestor && ancestor != site.cut; ancestor = ancestor->get_prev()) {
      const Module *module = ancestor->get_module();
      if (module && (module->get_type() == ModuleType::Tofino_If || module->get_type() == ModuleType::Tofino_Then ||
                     module->get_type() == ModuleType::Tofino_Else)) {
        return false;
      }
    }
    return true;
  };

  // What a site's steps of the run compute and read, by symbol.
  struct side_operands_t {
    bool read_by_run     = false;
    bool computed_by_run = false;
  };
  const auto run_symbols = [&](const site_t &site, const std::vector<DS_ID> &actions, std::unordered_set<std::string> &computed,
                               std::unordered_set<std::string> &read, std::unordered_set<const EPNode *> &steps_of_run) {
    side_operands_t side;
    const auto site_calls = [&](const std::string &op_id, const DS_ID &action) {
      const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id);
      const DS_ID &called                        = reuse ? reuse->action : action;
      return std::find(site.own.begin(), site.own.end(), called) != site.own.end() ||
             std::find(site.reused.begin(), site.reused.end(), called) != site.reused.end();
    };
    const auto in_run = [&](const std::string &op_id, const DS_ID &action) {
      const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id);
      const DS_ID &called                        = reuse ? reuse->action : action;
      return std::find(actions.begin(), actions.end(), called) != actions.end();
    };
    const auto add_reads = [&](klee::ref<klee::Expr> expr) {
      if (!expr.isNull()) {
        for (const std::string &name : symbol_t::get_symbols_names(expr)) {
          read.insert(name);
        }
      }
    };
    for (const EPNode *step : compute_run_steps(site.first)) {
      const Module *module = step->get_module();
      std::string op_id;
      DS_ID action;
      klee::ref<klee::Expr> out;
      klee::ref<klee::Expr> value;
      std::vector<compute_operand_t> operands;
      switch (module->get_type()) {
      case ModuleType::Tofino_ArithmeticOp: {
        const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
        op_id                          = op->get_op_id();
        action                         = op->get_action_id();
        out                            = op->get_out();
        value                          = op->get_value();
        operands                       = op->get_operands();
      } break;
      case ModuleType::Tofino_RotateLeft: {
        const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
        op_id                         = rot->get_op_id();
        action                        = rot->get_action_id();
        out                           = rot->get_out();
        value                         = rot->get_x();
        operands                      = rot->get_operands();
      } break;
      case ModuleType::Tofino_RotateLeftShifts: {
        const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
        op_id                               = rot->get_or_op_id();
        action                              = rot->get_or_action_id();
        out                                 = rot->get_out();
        value                               = rot->get_x();
        operands                            = rot->get_operands();
      } break;
      case ModuleType::Tofino_If:
        operands = dynamic_cast<const Tofino::If *>(module)->get_materialized_operands();
        break;
      default:
        continue;
      }
      const bool step_in_run = !op_id.empty() && in_run(op_id, action);
      for (const compute_operand_t &operand : operands) {
        const bool operand_in_run = in_run(operand.op_id, operand.action_id);
        side.read_by_run |= step_in_run && !operand_in_run && site_calls(operand.op_id, operand.action_id);
        side.computed_by_run |= !step_in_run && operand_in_run;
      }
      if (!step_in_run) {
        continue;
      }
      steps_of_run.insert(step);
      std::string symbol;
      if (!out.isNull() && LibCore::is_readLSB(out, symbol)) {
        computed.insert(symbol);
      }
      add_reads(value);
      for (const compute_operand_t &operand : operands) {
        add_reads(operand.expr);
      }
    }
    return side;
  };
  const auto words_written_by_ops_of_other_sites = [&](const site_t &site, const std::vector<DS_ID> &actions) {
    std::unordered_map<code_t, std::string> op_of_word;
    for (const DS_ID &id : actions) {
      const auto ops_it = site.reused_ops.find(id);
      if (ops_it == site.reused_ops.end()) {
        continue;
      }
      const ComputeAction *action = dynamic_cast<const ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(id));
      for (const compute_op_t &op : action->ops) {
        const auto word_it = slot_fields.find(op.id);
        if (!ops_it->second.contains(op.id) && word_it != slot_fields.end()) {
          op_of_word.insert({word_it->second.name, op.id});
        }
      }
    }
    return op_of_word;
  };
  const auto writes_over_handed_value = [&](const site_t &site, const std::vector<DS_ID> &actions) {
    const std::unordered_map<code_t, std::string> op_of_word_written_by_other_sites = words_written_by_ops_of_other_sites(site, actions);
    if (op_of_word_written_by_other_sites.empty()) {
      return false;
    }
    std::vector<const EPNode *> pending{site.first};
    while (!pending.empty()) {
      const EPNode *ep_node = pending.back();
      pending.pop_back();
      pending.insert(pending.end(), ep_node->get_children().begin(), ep_node->get_children().end());
      const Module *module = ep_node->get_module();
      if (!module || module->get_type() != ModuleType::Tofino_SendToController) {
        continue;
      }
      for (const symbol_t &symbol : dynamic_cast<const Tofino::SendToController *>(module)->get_symbols().get()) {
        const std::optional<std::string> producer = tofino_ctx->get_producer(tofino_ctx->canonical_value(symbol.expr));
        if (!producer) {
          continue;
        }
        const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(*producer);
        const std::string op_id                    = reuse ? reuse->op.id : *producer;
        const auto word_it                         = slot_fields.find(op_id);
        const auto foreign_it =
            word_it == slot_fields.end() ? op_of_word_written_by_other_sites.end() : op_of_word_written_by_other_sites.find(word_it->second.name);
        if (foreign_it != op_of_word_written_by_other_sites.end() && foreign_it->second != op_id) {
          return true;
        }
      }
    }
    return false;
  };
  const auto shared_run_place = [&](const group_t &group, const shared_run_t &run) {
    bool after  = true;
    bool before = true;
    for (const size_t id : group.site_ids) {
      std::unordered_set<std::string> computed;
      std::unordered_set<std::string> read;
      std::unordered_set<const EPNode *> steps_of_run;
      const side_operands_t side = run_symbols(sites[id], run.actions, computed, read, steps_of_run);
      after &= !side.computed_by_run;
      before &= !side.read_by_run && !writes_over_handed_value(sites[id], run.actions);
      for (const std::string &symbol : computed) {
        read.erase(symbol); // a step reading an earlier step of the run
      }

      // After: nothing on the site's path past it reads what the run computes, and the path does
      // not leave the pass (the next pass, or the controller, would get it uncomputed).
      std::vector<const EPNode *> pending{sites[id].first};
      while (after && !pending.empty()) {
        const EPNode *ep_node = pending.back();
        pending.pop_back();
        pending.insert(pending.end(), ep_node->get_children().begin(), ep_node->get_children().end());
        const Module *module = ep_node->get_module();
        if (!module || steps_of_run.contains(ep_node)) {
          continue;
        }
        if (module->get_type() == ModuleType::Tofino_Recirculate || module->get_type() == ModuleType::Tofino_SendToEgress ||
            module->get_type() == ModuleType::Tofino_SendToController) {
          after = false;
        } else if (module->get_node()) {
          const Symbols used = module->get_node()->get_used_symbols();
          after              = std::none_of(computed.begin(), computed.end(), [&](const std::string &symbol) { return used.has(symbol); });
        }
      }

      // Before: nothing between the If and the site produces what the run reads.
      for (const EPNode *ancestor = sites[id].first->get_prev(); before && ancestor && ancestor != run.join; ancestor = ancestor->get_prev()) {
        const Module *module     = ancestor->get_module();
        const LibBDD::Call *call = module && module->get_node() ? dynamic_cast<const LibBDD::Call *>(module->get_node()) : nullptr;
        if (call) {
          for (const std::string &symbol : read) {
            before &= !call->get_local_symbols().has(symbol);
          }
        }
      }
    }
    return after ? run_place_t::AfterJoin : before ? run_place_t::BeforeJoin : run_place_t::Sites;
  };

  for (auto &[key, group] : groups) {
    shared_run_t run;
    run.actions = group.actions;
    std::stable_sort(run.actions.begin(), run.actions.end(), [this](const DS_ID &a, const DS_ID &b) { return called_before(a, b); });
    std::set<const EPNode *> firsts;
    for (const size_t id : group.site_ids) {
      firsts.insert(sites[id].first);
    }
    run.sites.insert(firsts.begin(), firsts.end());
    if (!sites[*group.site_ids.begin()].egress) {
      run.join = join_of(firsts);
      if (!run.join || !run.join->get_module() || run.join->get_module()->get_type() != ModuleType::Tofino_If) {
        continue;
      }
      // After the If the calls run once every arm is done: only if no site's path reads what they
      // compute. Before it they run on every path through the If, which a stateless action may:
      // only if nothing between the If and a site produces what they read. Neither, and each
      // site calls the actions itself.
      const run_place_t place = shared_run_place(group, run);
      if (place == run_place_t::Sites) {
        continue;
      }
      run.before_join = place == run_place_t::BeforeJoin;
      if (!run.before_join) {
        const var_t flag = alloc_var("shared_run_" + std::to_string(shared_runs.size()), 1, EXACT_NAME | IS_INGRESS_METADATA | SKIP_STACK_ALLOC);
        declare_var_in_ingress_metadata(flag);
        run.flag             = flag.name;
        coder_t &apply_start = code_template.get(MARKER_INGRESS_APPLY_START);
        apply_start.indent();
        apply_start << run.flag << " = 0;\n";
      }
    } else {
      // Each site the whole of its block's top level, each block once: the ladder can then nest
      // what else the block does under its own code path.
      std::set<const EPNode *> cuts;
      bool mergeable = true;
      for (const size_t id : group.site_ids) {
        const site_t &site = sites[id];
        mergeable &= site.cut && !cuts.contains(site.cut) && at_block_top(site);
        cuts.insert(site.cut);
      }
      if (!mergeable) {
        continue;
      }
      run.egress_cuts.assign(cuts.begin(), cuts.end());
    }
    const size_t index = shared_runs.size();
    for (const EPNode *site : run.sites) {
      shared_runs_by_site[site].push_back(index);
    }
    if (run.join) {
      shared_runs_by_join[run.join].push_back(index);
    }
    shared_runs.push_back(run);
  }
  // Sites in other passes calling a site's actions: a loop's iterations running where an earlier
  // one ran (loop_key_t). Every site calling an action is a site of its run, and the actions with
  // the same sites are one run; an action some caller runs only part of stays with its callers.
  // In the egress the blocks merge as above. In the ingress one pass's block is not another's, so
  // the calls follow the passes' whole if / else chain under a flag -- only where a site's other
  // actions come before them and nothing after the site in its pass reads what they compute.
  std::unordered_set<DS_ID> run_actions;
  std::unordered_set<const EPNode *> merged_cuts;
  for (const shared_run_t &run : shared_runs) {
    run_actions.insert(run.actions.begin(), run.actions.end());
    merged_cuts.insert(run.egress_cuts.begin(), run.egress_cuts.end());
  }
  std::string follow_why; // Why can_follow_passes refused its site last.
  const auto can_follow_passes = [&](const site_t &site, const std::vector<DS_ID> &calls) {
    const auto called = [&](const DS_ID &action) { return std::find(calls.begin(), calls.end(), action) != calls.end(); };
    // The symbols the calls compute on this site's path, with the op whose word holds each.
    std::unordered_map<std::string, std::string> computed;
    const std::vector<const EPNode *> steps = compute_run_steps(site.first);
    for (const EPNode *step : steps) {
      const Module *module = step->get_module();
      std::string op_id;
      klee::ref<klee::Expr> out;
      DS_ID action;
      switch (module->get_type()) {
      case ModuleType::Tofino_ArithmeticOp: {
        const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
        op_id                          = op->get_op_id();
        out                            = op->get_out();
        action                         = op->get_action_id();
      } break;
      case ModuleType::Tofino_RotateLeft: {
        const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
        op_id                         = rot->get_op_id();
        out                           = rot->get_out();
        action                        = rot->get_action_id();
      } break;
      case ModuleType::Tofino_RotateLeftShifts: {
        const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
        op_id                               = rot->get_or_op_id();
        out                                 = rot->get_out();
        action                              = rot->get_or_action_id();
      } break;
      default:
        continue;
      }
      std::string symbol;
      if (called(action) && !out.isNull() && LibCore::is_readLSB(out, symbol)) {
        const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id);
        computed[symbol]                           = reuse ? reuse->op.id : op_id;
      }
    }
    // The run's other ops stay in the block, ahead of the calls: none of them may read what the calls compute.
    const auto reads_computed = [&](klee::ref<klee::Expr> expr) {
      if (expr.isNull()) {
        return false;
      }
      for (const std::string &name : symbol_t::get_symbols_names(expr)) {
        if (computed.contains(name)) {
          return true;
        }
      }
      return false;
    };
    for (const EPNode *step : steps) {
      const Module *module = step->get_module();
      std::vector<std::pair<DS_ID, klee::ref<klee::Expr>>> reads; // (action, what it reads)
      std::vector<compute_operand_t> operands;
      switch (module->get_type()) {
      case ModuleType::Tofino_ArithmeticOp: {
        const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
        reads.emplace_back(op->get_action_id(), op->get_value());
        operands = op->get_operands();
      } break;
      case ModuleType::Tofino_RotateLeft: {
        const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
        reads.emplace_back(rot->get_action_id(), rot->get_x());
        operands = rot->get_operands();
      } break;
      case ModuleType::Tofino_RotateLeftShifts: {
        const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
        reads.emplace_back(rot->get_or_action_id(), rot->get_x());
        operands = rot->get_operands();
      } break;
      case ModuleType::Tofino_If:
        operands = dynamic_cast<const Tofino::If *>(module)->get_materialized_operands();
        break;
      default:
        break;
      }
      const DS_ID reader = reads.empty() ? "" : reads.front().first;
      for (const compute_operand_t &operand : operands) {
        const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(operand.op_id);
        if (called(reuse ? reuse->action : operand.action_id) && !called(reader)) {
          follow_why = "the step at node " + std::to_string(module->get_node()->get_id()) + " reads the operand " + operand.op_id;
          return false;
        }
        reads.emplace_back(operand.action_id, operand.expr);
      }
      for (const auto &[action, expr] : reads) {
        if (!called(action) && reads_computed(expr)) {
          follow_why = "the run's " + action + " reads what the calls compute";
          return false;
        }
      }
    }
    std::vector<const EPNode *> pending(steps.back()->get_children().begin(), steps.back()->get_children().end());
    while (!pending.empty()) {
      const EPNode *ep_node = pending.back();
      pending.pop_back();
      const Module *module = ep_node->get_module();
      if (module && (module->get_type() == ModuleType::Tofino_Recirculate || module->get_type() == ModuleType::Tofino_SendToEgress)) {
        // The next pass reads the words the calls wrote; anything else would be copied before them.
        for (const auto &[symbol, op_id] : computed) {
          if (!slot_fields.contains(op_id)) {
            follow_why = "the cut copies " + symbol + ", which has no word";
            return false;
          }
        }
        continue;
      }
      if (module && module->get_node()) {
        Symbols used = module->get_node()->get_used_symbols();
        if (module->get_type() == ModuleType::Tofino_SendToController) {
          for (const symbol_t &symbol : dynamic_cast<const Tofino::SendToController *>(module)->get_symbols().get()) {
            used.add(symbol);
          }
        }
        for (const auto &[symbol, op_id] : computed) {
          if (used.has(symbol)) {
            follow_why = module->get_name() + " at node " + std::to_string(module->get_node()->get_id()) + " reads " + symbol;
            return false;
          }
        }
      }
      pending.insert(pending.end(), ep_node->get_children().begin(), ep_node->get_children().end());
    }
    return true;
  };
  // Ingress runs are checked together: a site's other hoisted runs follow the passes too, so what
  // they compute is no read before the calls. A site one of them cannot follow drops them all.
  struct candidate_t {
    size_t owner;
    std::set<size_t> ids;
    std::vector<DS_ID> actions;
    bool alive = true;
  };
  std::vector<candidate_t> ingress_candidates;
  std::vector<candidate_t> egress_candidates;
  std::unordered_set<DS_ID> candidate_actions; // Every action some candidate holds.
  const auto commit_run = [&](shared_run_t &run, bool egress) {
    if (!egress) {
      const var_t flag = alloc_var("shared_run_" + std::to_string(shared_runs.size()), 1, EXACT_NAME | IS_INGRESS_METADATA | SKIP_STACK_ALLOC);
      declare_var_in_ingress_metadata(flag);
      run.flag             = flag.name;
      run.after_passes     = true;
      coder_t &apply_start = code_template.get(MARKER_INGRESS_APPLY_START);
      apply_start.indent();
      apply_start << run.flag << " = 0;\n";
    }
    const size_t index = shared_runs.size();
    for (const EPNode *site : run.sites) {
      shared_runs_by_site[site].push_back(index);
    }
    run_actions.insert(run.actions.begin(), run.actions.end());
    shared_runs.push_back(run);
  };
  const auto sorted_by_stage = [&](std::vector<DS_ID> actions) {
    std::stable_sort(actions.begin(), actions.end(), [this](const DS_ID &a, const DS_ID &b) { return called_before(a, b); });
    return actions;
  };
  for (size_t x = 0; x < sites.size(); x++) {
    const site_t &X = sites[x];
    std::map<std::set<size_t>, std::vector<DS_ID>> by_sites;
    for (const DS_ID &action : X.own) {
      // Several sites can count one action as their own (an op of each named what it computes):
      // it belongs to one run, or the passes would call it once per run.
      if (run_actions.contains(action) || candidate_actions.contains(action)) {
        continue;
      }
      const ComputeAction *compute = dynamic_cast<const ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action));
      std::set<size_t> ids{x};
      bool whole      = true;
      bool other_pass = false;
      for (size_t y = 0; y < sites.size(); y++) {
        if (y == x) {
          continue;
        }
        // A site calls the action whether it reuses it from another path or counts it as its own.
        if (std::find(sites[y].own.begin(), sites[y].own.end(), action) != sites[y].own.end()) {
          whole &= sites[y].egress == X.egress;
          other_pass |= sites[y].cut != X.cut;
          ids.insert(y);
          continue;
        }
        const auto ops_it = sites[y].reused_ops.find(action);
        if (ops_it == sites[y].reused_ops.end()) {
          continue;
        }
        whole &= sites[y].egress == X.egress && compute && ops_it->second.size() == compute->ops.size();
        other_pass |= sites[y].cut != X.cut;
        ids.insert(y);
      }
      if (ids.size() > 1 && whole && other_pass) {
        by_sites[ids].push_back(action);
      }
    }
    for (const auto &[ids, actions] : by_sites) {
      (X.egress ? egress_candidates : ingress_candidates).push_back({x, ids, sorted_by_stage(actions)});
      candidate_actions.insert(actions.begin(), actions.end());
    }
  }
  // Egress candidates sharing a block are one arm: every action called once, under the code paths
  // of the blocks calling it (the ladder in synthesize). A block must be its site's whole top level,
  // with one site, and in no run from before.
  {
    // A block's later runs (past a module that is no compute step) keep their calls: the ladder
    // splits a block at one marker.
    std::map<const EPNode *, size_t> first_site_of_cut;
    for (size_t id = 0; id < sites.size(); id++) {
      if (sites[id].egress) {
        first_site_of_cut.try_emplace(sites[id].cut, id);
      }
    }
    std::erase_if(egress_candidates, [&](const candidate_t &candidate) {
      for (const size_t id : candidate.ids) {
        if (first_site_of_cut.at(sites[id].cut) != id) {
          if (Walk::enabled()) {
            std::cerr << "[runs] " << candidate.actions.size() << " egress action(s) called by the second run of a block, at node "
                      << sites[id].first->get_module()->get_node()->get_id() << ": left with their callers\n";
          }
          return true;
        }
      }
      return false;
    });
    std::vector<size_t> parent(egress_candidates.size());
    for (size_t i = 0; i < parent.size(); i++) {
      parent[i] = i;
    }
    const std::function<size_t(size_t)> root = [&](size_t i) { return parent[i] == i ? i : parent[i] = root(parent[i]); };
    std::map<const EPNode *, size_t> candidate_of_cut;
    for (size_t i = 0; i < egress_candidates.size(); i++) {
      for (const size_t id : egress_candidates[i].ids) {
        const auto [cut_it, inserted] = candidate_of_cut.try_emplace(sites[id].cut, i);
        if (!inserted) {
          parent[root(i)] = root(cut_it->second);
        }
      }
    }
    std::map<size_t, std::vector<size_t>> components;
    for (size_t i = 0; i < egress_candidates.size(); i++) {
      components[root(i)].push_back(i);
    }
    for (const auto &[_, members] : components) {
      shared_run_t run;
      std::set<size_t> ids;
      std::vector<DS_ID> actions;
      for (const size_t i : members) {
        ids.insert(egress_candidates[i].ids.begin(), egress_candidates[i].ids.end());
        for (const DS_ID &action : egress_candidates[i].actions) {
          actions.push_back(action);
          for (const size_t id : egress_candidates[i].ids) {
            run.callers[action].push_back(sites[id].cut);
          }
        }
      }
      run.actions = sorted_by_stage(actions);
      bool fits   = true;
      std::set<const EPNode *> cuts;
      std::stringstream why;
      for (const size_t id : ids) {
        const site_t &site = sites[id];
        run.sites.insert(site.first);
        why << " " << site.first->get_module()->get_node()->get_id();
        const char *refusal = !site.cut                        ? "(no cut)"
                              : cuts.contains(site.cut)        ? "(its block twice)"
                              : merged_cuts.contains(site.cut) ? "(its block in another run)"
                              : !at_block_top(site)            ? "(not at its block's top)"
                                                               : nullptr;
        if (refusal) {
          why << refusal;
          fits = false;
        }
        cuts.insert(site.cut);
      }
      if (Walk::enabled()) {
        std::cerr << "[runs] " << run.actions.size() << " egress action(s) of " << members.size() << " run(s) called in " << ids.size()
                  << " sites across passes: " << (fits ? "one arm" : "left with their callers") << "; sites" << why.str() << "\n";
      }
      if (!fits) {
        continue;
      }
      run.egress_cuts.assign(cuts.begin(), cuts.end());
      merged_cuts.insert(cuts.begin(), cuts.end());
      commit_run(run, true);
    }
  }
  for (bool changed = true; changed;) {
    changed = false;
    std::map<size_t, std::vector<DS_ID>> hoisted; // By site: every live candidate's actions it calls.
    for (const candidate_t &candidate : ingress_candidates) {
      if (!candidate.alive) {
        continue;
      }
      for (const size_t id : candidate.ids) {
        hoisted[id].insert(hoisted[id].end(), candidate.actions.begin(), candidate.actions.end());
      }
    }
    for (const auto &[id, actions] : hoisted) {
      if (can_follow_passes(sites[id], actions)) {
        continue;
      }
      if (Walk::enabled()) {
        std::cerr << "[runs] the ingress site at node " << sites[id].first->get_module()->get_node()->get_id()
                  << " reads what its runs compute before the passes end (" << follow_why << "): its runs stay with their callers\n";
      }
      for (candidate_t &candidate : ingress_candidates) {
        if (candidate.alive && candidate.ids.contains(id)) {
          candidate.alive = false;
          changed         = true;
        }
      }
    }
  }
  for (const candidate_t &candidate : ingress_candidates) {
    if (Walk::enabled()) {
      std::cerr << "[runs] " << candidate.actions.size() << " ingress action(s) of the run at node "
                << sites[candidate.owner].first->get_module()->get_node()->get_id() << " called in " << candidate.ids.size()
                << " sites across passes: " << (candidate.alive ? "after the passes" : "left with their callers") << "\n";
    }
    if (!candidate.alive) {
      continue;
    }
    shared_run_t run;
    run.actions = candidate.actions;
    for (const size_t id : candidate.ids) {
      run.sites.insert(sites[id].first);
    }
    commit_run(run, false);
  }

  if (Walk::enabled()) {
    for (size_t r = 0; r < shared_runs.size(); r++) {
      std::cerr << "[runs] shared run " << r << ": " << shared_runs[r].actions.size() << " actions, " << shared_runs[r].sites.size() << " sites, "
                << (shared_runs[r].after_passes ? "after the passes under a flag"
                    : shared_runs[r].join       ? "joined under a flag"
                                                : "one egress arm")
                << "\n";
    }
  }
}

void TofinoSynthesizer::emit_shared_runs_before(const EPNode *join) {
  const auto runs_it = shared_runs_by_join.find(join);
  if (runs_it == shared_runs_by_join.end()) {
    return;
  }
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);
  for (const size_t r : runs_it->second) {
    const shared_run_t &run = shared_runs[r];
    if (!run.before_join) {
      continue;
    }
    // The actions are declared by their sites, which come later: the calls replace the marker
    // once the whole program is written (synthesize).
    ingress_apply.indent();
    ingress_apply << SHARED_RUN_BEFORE_MARKER << (i64)r << "\n";
  }
}

code_t TofinoSynthesizer::expand_shared_runs_before(const code_t &program) const {
  const std::regex marker("^(\\s*)" + std::string(SHARED_RUN_BEFORE_MARKER) + "(\\d+)\\s*$");
  std::stringstream in(program);
  std::stringstream out;
  for (code_t line; std::getline(in, line);) {
    std::smatch m;
    if (!std::regex_match(line, m, marker)) {
      out << line << "\n";
      continue;
    }
    for (const code_t &call : shared_run_calls(shared_runs.at(std::stoul(m[2].str())))) {
      out << m[1].str() << call << "\n";
    }
  }
  return out.str();
}

void TofinoSynthesizer::plan_early_lookups(const EP *ep) {
  ep->get_root()->visit_nodes([&](const EPNode *ep_node) {
    const Module *module = ep_node->get_module();
    if (!module) {
      return EPNodeVisitAction::Continue;
    }
    std::unordered_set<bdd_node_id_t> skipped;
    if (module->get_type() == ModuleType::Tofino_DecisionTreePredict) {
      const LibBDD::Call *predict     = dynamic_cast<const LibBDD::Call *>(module->get_node());
      const decision_tree_data_t data = TofinoModuleFactory::get_decision_tree_data(ep->get_ctx(), predict);
      skipped                         = TofinoModuleFactory::get_ifs_skipped_by_prediction(ep, predict, data, nullptr, ep_node);
    } else if (module->get_type() == ModuleType::Tofino_HashObj) {
      const Tofino::HashObj *hash = dynamic_cast<const Tofino::HashObj *>(module);
      skipped                     = TofinoModuleFactory::get_ifs_skipped_by_hash(ep, module->get_node(), hash->get_in(), ep_node);
    } else if (module->get_type() == ModuleType::Tofino_Crc32HasherHash) {
      const Tofino::Crc32HasherHash *hash = dynamic_cast<const Tofino::Crc32HasherHash *>(module);
      skipped                             = TofinoModuleFactory::get_ifs_skipped_by_hash(ep, module->get_node(), hash->get_in(), ep_node);
    }
    if (skipped.empty()) {
      return EPNodeVisitAction::Continue;
    }

    // Up to the outermost If skipped, through the parser guards the prediction stays under.
    early_lookup_t lookup{nullptr, {}};
    size_t ifs_left     = skipped.size();
    const EPNode *child = ep_node;
    for (const EPNode *n = ep_node->get_prev(); n && ifs_left > 0; child = n, n = n->get_prev()) {
      const Module *guard = n->get_module();
      if (guard->get_type() == ModuleType::Tofino_If && skipped.contains(guard->get_node()->get_id())) {
        lookup.ahead_of = n;
        ifs_left--;
      } else if (guard->get_type() == ModuleType::Tofino_ParserCondition) {
        lookup.guards.emplace_back(n->get_id(), n->get_children().front() == child);
      } else if (guard->get_type() == ModuleType::Tofino_ParserExtraction) {
        lookup.guards.emplace_back(n->get_id(), true);
      }
    }
    assert_or_panic(ifs_left == 0 && lookup.ahead_of, "Lookup %lu: an If it runs ahead of is not on its path", ep_node->get_id());
    std::reverse(lookup.guards.begin(), lookup.guards.end());
    early_blocks[lookup.ahead_of->get_id()];
    early_lookups.emplace(ep_node, std::move(lookup));
    return EPNodeVisitAction::Continue;
  });
}

void TofinoSynthesizer::emit_early_lookups_marker(const EPNode *if_node) {
  if (!early_blocks.contains(if_node->get_id())) {
    return;
  }
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);
  ingress_apply.indent();
  ingress_apply << EARLY_LOOKUPS_MARKER << if_node->get_id() << "\n";
}

void TofinoSynthesizer::add_early_lookup(const early_lookup_t &lookup, const std::vector<code_t> &statements) {
  early_block_t *block = &early_blocks.at(lookup.ahead_of->get_id());
  for (const auto &[guard, on_true] : lookup.guards) {
    auto it = std::find_if(block->guards.begin(), block->guards.end(), [guard](const early_guard_t &g) { return g.guard == guard; });
    if (it == block->guards.end()) {
      block->guards.push_back({guard, std::make_unique<early_block_t>(), std::make_unique<early_block_t>()});
      it = std::prev(block->guards.end());
    }
    block = on_true ? it->on_true.get() : it->on_false.get();
  }
  block->statements.insert(block->statements.end(), statements.begin(), statements.end());
}

code_t TofinoSynthesizer::expand_early_lookups(const code_t &program) const {
  const std::regex marker("^(\\s*)" + std::string(EARLY_LOOKUPS_MARKER) + "(\\d+)\\s*$");
  const auto empty = [](const early_block_t &block) { return block.statements.empty() && block.guards.empty(); };

  std::stringstream out;
  const std::function<void(const early_block_t &, const code_t &)> write = [&](const early_block_t &block, const code_t &indent) {
    for (const code_t &statement : block.statements) {
      out << indent << statement << "\n";
    }
    for (const early_guard_t &guard : block.guards) {
      const code_t &condition = guard_conditions.at(guard.guard);
      if (empty(*guard.on_true)) {
        out << indent << "if (!(" << condition << ")) {\n";
        write(*guard.on_false, indent + "  ");
        out << indent << "}\n";
        continue;
      }
      out << indent << "if (" << condition << ") {\n";
      write(*guard.on_true, indent + "  ");
      if (!empty(*guard.on_false)) {
        out << indent << "} else {\n";
        write(*guard.on_false, indent + "  ");
      }
      out << indent << "}\n";
    }
  };

  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    std::smatch m;
    if (!std::regex_match(line, m, marker)) {
      out << line << "\n";
      continue;
    }
    write(early_blocks.at(std::stoull(m[2].str())), m[1].str());
  }
  return out.str();
}

void TofinoSynthesizer::emit_shared_runs_after(const EPNode *join) {
  const auto runs_it = shared_runs_by_join.find(join);
  if (runs_it == shared_runs_by_join.end()) {
    return;
  }
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);
  for (const size_t r : runs_it->second) {
    const shared_run_t &run = shared_runs[r];
    if (run.before_join) {
      continue;
    }
    ingress_apply.indent();
    ingress_apply << "if (" << run.flag << " == 1) {\n";
    ingress_apply.inc();
    for (const code_t &call : shared_run_calls(run)) {
      ingress_apply.indent();
      ingress_apply << call << "\n";
    }
    ingress_apply.dec();
    ingress_apply.indent();
    ingress_apply << "}\n";
  }
}

bool TofinoSynthesizer::compute_action_folded(const DS_ID &action) const {
  const auto statements_it = action_statements.find(action);
  return statements_it == action_statements.end() || statements_it->second.empty();
}

bool TofinoSynthesizer::overwrites_loop_state(const DS_ID &action) const {
  const TofinoContext *tofino_ctx = target_ep->get_ctx().get_target_ctx<TofinoContext>();
  if (!loop_step_ops) {
    loop_step_ops.emplace();
    for (const LibBDD::loop_t &loop : target_ep->get_ctx().get_loops(target_ep->get_bdd()).loops) {
      for (const LibBDD::loop_step_t &step : loop.steps) {
        if (const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(target_ep->get_bdd()->get_node_by_id(step.node))) {
          loop_step_ops->insert(call->get_call().function_name + "_" + std::to_string(step.node));
        }
      }
    }
  }
  if (loop_step_ops->empty() || !tofino_ctx->get_data_structures().has(action)) {
    return false;
  }
  const ComputeAction *compute_action = dynamic_cast<const ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action));
  if (!compute_action) {
    return false;
  }
  return std::any_of(compute_action->ops.begin(), compute_action->ops.end(), [&](const compute_op_t &op) { return loop_step_ops->contains(op.id); });
}

void TofinoSynthesizer::check_state_word_budget(const code_t &program) const {
  // The words of a chain sliced by its rotates are one rotational cluster, which bf-p4c allocates
  // inside one container group of normal and mocha 32-bit containers
  // (tofino/experiments/compute/README.md, "What a gress's chain may hold"). The cluster holds the
  // state words and the 32-bit packet words an ALU statement or a swap moves to or from one of its
  // words; what the hash unit reads ties nothing. A word the gress writes other than by a whole-word
  // move needs a normal container, a state word whatever writes it; the rest take the mocha ones
  // first. Read off the program as written, the very text bf-p4c gets.
  const tna_properties_t &properties = target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().tna_config.properties;
  const size_t NORMAL_CONTAINERS     = properties.phv_normal_containers_per_group;
  const size_t MOCHA_CONTAINERS      = properties.phv_mocha_containers_per_group;
  static const std::regex state_word(R"(hdr\.s[tc]\.s32_\d+)");
  static const std::regex word(R"(hdr\.[\w.]+)");
  static const std::regex assignment(R"(^\s*(@in_hash \{ )?(hdr\.[\w.]+)(\[\d+:\d+\])? = (.*?);)");
  static const std::regex plain_value(R"([A-Za-z_][\w.]*)");

  std::unordered_set<code_t> packet_words;
  for (const auto &[chunk, fields] : hdr_fields_by_hdr) {
    for (const hdr_field_t &field : fields) {
      if (field.width == 32) {
        packet_words.insert(field.name);
      }
    }
  }
  const auto is_chain_state_word = [&](const code_t &name) { return std::regex_match(name, state_word); };

  struct statement_t {
    bool in_hash;
    std::set<code_t> words;
  };
  for (const auto &[gress, start, end] :
       {std::tuple{"ingress", "control Ingress(", "control IngressDeparser("}, std::tuple{"egress", "control Egress(", "control EgressDeparser("}}) {
    const size_t from = program.find(start);
    const size_t to   = from == code_t::npos ? code_t::npos : program.find(end, from);
    if (to == code_t::npos) {
      continue;
    }
    std::vector<statement_t> statements;
    std::set<code_t> written;
    std::stringstream body(program.substr(from, to - from));
    for (code_t line; std::getline(body, line);) {
      std::smatch m;
      const bool assigns = std::regex_search(line, m, assignment);
      if (!assigns && line.find("swap32(") == code_t::npos) {
        continue;
      }
      statement_t statement{assigns && m[1].matched, {}};
      for (std::sregex_iterator it(line.begin(), line.end(), word), done; it != done; ++it) {
        if (is_chain_state_word(it->str()) || packet_words.contains(it->str())) {
          statement.words.insert(it->str());
        }
      }
      if (assigns) {
        const code_t dst = m[2].str();
        const bool moved = !m[1].matched && !m[3].matched && std::regex_match(m[4].str(), plain_value);
        if (is_chain_state_word(dst) || !moved) {
          written.insert(dst);
        }
      }
      statements.push_back(statement);
    }

    std::set<code_t> chain;
    for (const statement_t &statement : statements) {
      for (const code_t &name : statement.words) {
        if (is_chain_state_word(name)) {
          chain.insert(name);
        }
      }
    }
    const size_t state_words = chain.size();
    for (bool grew = true; grew;) {
      grew = false;
      for (const statement_t &statement : statements) {
        if (statement.in_hash ||
            std::none_of(statement.words.begin(), statement.words.end(), [&](const code_t &name) { return chain.contains(name); })) {
          continue;
        }
        for (const code_t &name : statement.words) {
          grew |= chain.insert(name).second;
        }
      }
    }
    const size_t normal_words = std::count_if(chain.begin(), chain.end(), [&](const code_t &name) { return written.contains(name); });
    const size_t other_words  = chain.size() - normal_words;
    const size_t normal       = normal_words + (other_words > MOCHA_CONTAINERS ? other_words - MOCHA_CONTAINERS : 0);
    if (Walk::enabled() && state_words > 0) {
      std::cerr << "[homes] " << gress << " chain: " << state_words << " state words, " << chain.size() - state_words << " packet words, " << normal
                << " of " << NORMAL_CONTAINERS << " normal containers\n";
    }
    if (normal > NORMAL_CONTAINERS) {
      panic("The %s hash chain does not fit one PHV container group: of its %zu words (%zu state, %zu packet), %zu are written other than by a "
            "move and %zu more spill out of the mocha containers, %zu normal 32-bit containers where a group has %zu (bf-p4c would fail PHV "
            "allocation).",
            gress, chain.size(), state_words, chain.size() - state_words, normal_words, normal - normal_words, normal, NORMAL_CONTAINERS);
    }
  }
}

// A metadata field the program reads in pieces (several slices, or one cut at no byte boundary)
// cannot be copied whole into a header that packs it with other fields: bf-p4c takes every piece for a
// source of its own and the action for one with too many ("requires too many sources", whatever
// PHV pragma the field is given; tofino/experiments/sliced-field-to-header). Through the hash unit
// the copy is one source. Which fields are read in pieces is only known once the whole program is
// written, hence this pass over its text: the copies into the CPU and recirculation headers.
code_t TofinoSynthesizer::copy_fields_read_in_pieces_through_hash(const code_t &program) {
  std::unordered_map<code_t, bits_t> widths;
  const std::regex declaration("^\\s*bit<(\\d+)> ([A-Za-z0-9_]+);");
  const std::regex slice("meta\\.([A-Za-z0-9_]+)\\[(\\d+):(\\d+)\\]");
  const std::regex copy("^(\\s*)(hdr\\.(?:cpu|recirc)\\.[A-Za-z0-9_]+ = meta\\.([A-Za-z0-9_]+);)\\s*$");

  std::vector<code_t> lines;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    lines.push_back(line);
    std::smatch m;
    if (std::regex_search(line, m, declaration)) {
      widths.insert({m[2].str(), static_cast<bits_t>(std::stoul(m[1].str()))});
    }
  }

  // Pieces bf-p4c takes for sources of their own: several of them (a hash's input bytes), or one
  // cut at a bit that is no byte boundary (the clock's [25:0]). One byte-aligned slice, like the
  // device's [15:0] every program reads, is copied whole as it is.
  std::unordered_map<code_t, std::set<std::pair<bits_t, bits_t>>> slices;
  for (const code_t &line : lines) {
    for (std::sregex_iterator it(line.begin(), line.end(), slice), end; it != end; ++it) {
      const code_t name = (*it)[1].str();
      const bits_t high = std::stoul((*it)[2].str());
      const bits_t low  = std::stoul((*it)[3].str());
      const auto width  = widths.find(name);
      if (width == widths.end() || low != 0 || high + 1 != width->second) {
        slices[name].insert({high, low});
      }
    }
  }
  std::unordered_set<code_t> read_in_pieces;
  for (const auto &[name, pieces] : slices) {
    const bool unaligned =
        std::any_of(pieces.begin(), pieces.end(), [](const auto &piece) { return piece.second % 8 != 0 || (piece.first + 1) % 8 != 0; });
    if (pieces.size() > 1 || unaligned) {
      read_in_pieces.insert(name);
    }
  }

  // Not in an action that takes action data: called bare from the apply block, it is a keyless
  // table, and bf-p4c rejects one whose action needs both the hash unit and action data.
  const std::regex action_with_data("^\\s*action [A-Za-z0-9_]+\\(\\s*[^)\\s][^)]*\\)\\s*\\{\\s*$");
  const std::regex block_end("^\\s*\\}\\s*$");
  bool in_action_with_data = false;

  std::stringstream out;
  for (const code_t &line : lines) {
    if (std::regex_match(line, action_with_data)) {
      in_action_with_data = true;
    } else if (in_action_with_data && std::regex_match(line, block_end)) {
      in_action_with_data = false;
    }

    std::smatch m;
    if (!in_action_with_data && std::regex_match(line, m, copy) && read_in_pieces.contains(m[3].str()) && widths.contains(m[3].str()) &&
        widths.at(m[3].str()) <= 32) {
      out << m[1].str() << "@in_hash { " << m[2].str() << " }\n";
    } else {
      out << line << "\n";
    }
  }
  return out.str();
}

// bf-p4c folds a run of consecutive bare assignments into one table, but a direct action call ends
// the run (p4c midend/actionSynthesis.cpp), and a stage holds 16 tables. Each register site writes
// its operand right before executing, so N sites in a row cost N tables of one assignment each.
// Moved above the executes that neither read nor write what they touch, the assignments form one
// run. The executes' reads and writes are the identifiers in their action and RegisterAction.
code_t TofinoSynthesizer::group_assignments_ahead_of_register_executes(const code_t &program) {
  const std::regex register_action_begin("^\\s*RegisterAction<.*>\\([A-Za-z0-9_]+\\) ([A-Za-z0-9_]+) = \\{\\s*$");
  const std::regex register_action_end("^\\s*\\};\\s*$");
  const std::regex exec_action_begin("^\\s*action (regexec_[A-Za-z0-9_]+)\\(\\) \\{\\s*$");
  const std::regex block_end("^\\s*\\}\\s*$");
  const std::regex execute_call("([A-Za-z0-9_]+)\\.execute\\(");
  const std::regex identifier("[A-Za-z_][A-Za-z0-9_]*(?:\\.[A-Za-z_][A-Za-z0-9_]*)*");
  const std::regex assignment("^(\\s*)[A-Za-z_][A-Za-z0-9_.]*(?:\\[\\d+:\\d+\\])? = [^;{}]*;\\s*$");
  const std::regex method_call("\\.[A-Za-z_][A-Za-z0-9_]*\\s*\\(");
  const std::regex exec_call("^(\\s*)(regexec_[A-Za-z0-9_]+)\\(\\);\\s*$");
  const std::regex comment("^\\s*//.*$");
  const std::unordered_set<code_t> keywords{"bit", "int", "bool", "void", "true", "false", "in", "out", "inout", "apply", "value", "out_value"};

  auto identifiers = [&](const code_t &text, std::unordered_set<code_t> &into) {
    for (std::sregex_iterator it(text.begin(), text.end(), identifier), end; it != end; ++it) {
      if (!keywords.contains(it->str())) {
        into.insert(it->str());
      }
    }
  };

  std::vector<code_t> lines;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    lines.push_back(line);
  }

  std::unordered_map<code_t, code_t> register_action_bodies;
  std::unordered_map<code_t, code_t> exec_action_bodies;
  std::optional<code_t> in_register_action;
  std::optional<code_t> in_exec_action;
  for (const code_t &line : lines) {
    std::smatch m;
    if (std::regex_match(line, m, register_action_begin)) {
      in_register_action = m[1].str();
    } else if (in_register_action && std::regex_match(line, register_action_end)) {
      in_register_action.reset();
    } else if (in_register_action) {
      register_action_bodies[*in_register_action] += line + "\n";
    } else if (std::regex_match(line, m, exec_action_begin)) {
      in_exec_action = m[1].str();
    } else if (in_exec_action && std::regex_match(line, block_end)) {
      in_exec_action.reset();
    } else if (in_exec_action) {
      exec_action_bodies[*in_exec_action] += line + "\n";
    }
  }

  std::unordered_map<code_t, std::unordered_set<code_t>> touched_by_exec;
  for (const auto &[exec, body] : exec_action_bodies) {
    std::unordered_set<code_t> &touched = touched_by_exec[exec];
    identifiers(body, touched);
    for (std::sregex_iterator it(body.begin(), body.end(), execute_call), end; it != end; ++it) {
      const auto register_action = register_action_bodies.find((*it)[1].str());
      if (register_action != register_action_bodies.end()) {
        identifiers(register_action->second, touched);
      }
    }
  }

  std::vector<code_t> out;
  for (const code_t &line : lines) {
    std::smatch m;
    if (!std::regex_match(line, m, assignment) || std::regex_search(line, method_call)) {
      out.push_back(line);
      continue;
    }
    const code_t indent = m[1].str();
    std::unordered_set<code_t> used;
    identifiers(line, used);

    size_t at         = out.size();
    size_t insert_at  = out.size();
    bool crossed_exec = false;
    while (at > 0) {
      const code_t &previous = out[at - 1];
      if (std::regex_match(previous, comment)) {
        at--;
        continue;
      }
      std::smatch call;
      if (!std::regex_match(previous, call, exec_call) || call[1].str() != indent) {
        break;
      }
      const auto touched = touched_by_exec.find(call[2].str());
      if (touched == touched_by_exec.end() ||
          std::any_of(used.begin(), used.end(), [&](const code_t &name) { return touched->second.contains(name); })) {
        break;
      }
      at--;
      insert_at    = at;
      crossed_exec = true;
    }

    if (crossed_exec) {
      out.insert(out.begin() + insert_at, line);
    } else {
      out.push_back(line);
    }
  }

  std::stringstream result;
  for (const code_t &line : out) {
    result << line << "\n";
  }
  return result.str();
}

// Recirculations from different points of the program often go on with the same code, but every
// one gets a code path of its own, and logical tables are counted over all branches of a
// stage (16 per stage). Code paths whose code is the same up to the names of their own actions and
// metadata fields are merged: the recirculations that went to the later ones go to the first.
code_t TofinoSynthesizer::merge_identical_recirculation_code_paths(const code_t &program) {
  std::vector<code_t> lines;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    lines.push_back(line);
  }

  const std::regex first_arm("^(\\s*)if \\(hdr\\.recirc\\.code_path == (\\d+)\\) \\{\\s*$");
  const std::regex next_arm("^(\\s*)\\} else if \\(hdr\\.recirc\\.code_path == (\\d+)\\) \\{\\s*$");
  const std::regex chain_end("^(\\s*)\\}\\s*$");
  const std::regex comment("^\\s*//.*$");
  const std::regex action_decl("^\\s*action ([A-Za-z0-9_]+)\\(([^)]*)\\)\\s*\\{(.*)$");
  const std::regex field_decl("^\\s*bit<(\\d+)> ([A-Za-z0-9_]+);\\s*$");
  const std::regex declaration_line("^\\s*(bit<\\d+> |@pa_|action ).*$");
  const std::regex token("[A-Za-z_][A-Za-z0-9_]*(?:\\.[A-Za-z_][A-Za-z0-9_]*)*|[0-9][A-Za-z0-9_]*|\\S");

  struct arm_t {
    code_t code_path;
    size_t header; // The `if` line; the body runs to the next arm's header.
    size_t end;
  };
  std::vector<arm_t> arms;
  std::optional<code_t> chain_indent;
  for (size_t i = 0; i < lines.size(); i++) {
    std::smatch m;
    if (!chain_indent) {
      if (std::regex_match(lines[i], m, first_arm)) {
        chain_indent = m[1].str();
        arms.push_back({m[2].str(), i, i});
      }
      continue;
    }
    if (std::regex_match(lines[i], m, next_arm) && m[1].str() == *chain_indent) {
      arms.back().end = i;
      arms.push_back({m[2].str(), i, i});
    } else if (std::regex_match(lines[i], m, chain_end) && m[1].str() == *chain_indent) {
      arms.back().end = i;
      break;
    }
  }
  if (arms.size() < 2 || arms.back().end == arms.back().header) {
    return program;
  }

  struct action_t {
    code_t params;
    code_t body;
    size_t first_line;
    size_t last_line;
  };
  std::unordered_map<code_t, action_t> actions;
  std::unordered_map<code_t, code_t> field_widths;
  std::unordered_map<code_t, std::vector<size_t>> lines_using;
  for (size_t i = 0; i < lines.size(); i++) {
    for (std::sregex_iterator it(lines[i].begin(), lines[i].end(), token), end; it != end; ++it) {
      lines_using[it->str()].push_back(i);
    }
    std::smatch m;
    if (std::regex_match(lines[i], m, field_decl)) {
      field_widths["meta." + m[2].str()] = m[1].str();
    } else if (std::regex_match(lines[i], m, action_decl)) {
      action_t action{.params = m[2].str(), .body = {}, .first_line = i, .last_line = i};
      const code_t rest = m[3].str();
      if (rest.find('}') != code_t::npos) {
        action.body = rest.substr(0, rest.rfind('}'));
      } else {
        while (++i < lines.size() && !std::regex_match(lines[i], chain_end)) {
          action.body += lines[i] + "\n";
          for (std::sregex_iterator it(lines[i].begin(), lines[i].end(), token), end; it != end; ++it) {
            lines_using[it->str()].push_back(i);
          }
        }
        action.last_line = i;
      }
      actions[m[1].str()] = action;
    }
  }

  const auto tokens = [&](const code_t &text) {
    std::vector<code_t> found;
    for (std::sregex_iterator it(text.begin(), text.end(), token), end; it != end; ++it) {
      found.push_back(it->str());
    }
    return found;
  };
  const auto arm_tokens = [&](const arm_t &arm) {
    code_t text;
    for (size_t i = arm.header + 1; i < arm.end; i++) {
      if (!std::regex_match(lines[i], comment)) {
        text += lines[i] + "\n";
      }
    }
    return tokens(text);
  };
  const auto is_identifier = [](const code_t &t) { return std::isalpha(static_cast<unsigned char>(t[0])) || t[0] == '_'; };

  const auto equivalent = [&](const arm_t &a, const arm_t &b) {
    std::unordered_map<code_t, code_t> renamed;
    std::unordered_map<code_t, code_t> renamed_back;
    std::vector<std::pair<code_t, code_t>> pending;
    const auto unify = [&](const std::vector<code_t> &ta, const std::vector<code_t> &tb) {
      if (ta.size() != tb.size()) {
        return false;
      }
      for (size_t i = 0; i < ta.size(); i++) {
        if (ta[i] == tb[i]) {
          continue;
        }
        if (!is_identifier(ta[i]) || !is_identifier(tb[i])) {
          return false;
        }
        const auto known      = renamed.find(ta[i]);
        const auto known_back = renamed_back.find(tb[i]);
        if (known != renamed.end() || known_back != renamed_back.end()) {
          if (known == renamed.end() || known->second != tb[i]) {
            return false;
          }
          continue;
        }
        renamed[ta[i]]      = tb[i];
        renamed_back[tb[i]] = ta[i];
        pending.emplace_back(ta[i], tb[i]);
      }
      return true;
    };

    if (!unify(arm_tokens(a), arm_tokens(b))) {
      return false;
    }

    std::unordered_set<size_t> own_lines_a;
    std::unordered_set<size_t> own_lines_b;
    for (size_t i = a.header; i < a.end; i++) {
      own_lines_a.insert(i);
    }
    for (size_t i = b.header; i < b.end; i++) {
      own_lines_b.insert(i);
    }

    // Only fields of the same width and actions doing the same may differ.
    for (size_t p = 0; p < pending.size(); p++) {
      const auto [x, y] = pending[p];
      if (field_widths.contains(x) && field_widths.contains(y)) {
        if (field_widths.at(x) != field_widths.at(y)) {
          return false;
        }
      } else if (actions.contains(x) && actions.contains(y)) {
        const action_t &ax = actions.at(x);
        const action_t &ay = actions.at(y);
        if (ax.params != ay.params || !unify(tokens(ax.body), tokens(ay.body))) {
          return false;
        }
        for (size_t i = ax.first_line; i <= ax.last_line; i++) {
          own_lines_a.insert(i);
        }
        for (size_t i = ay.first_line; i <= ay.last_line; i++) {
          own_lines_b.insert(i);
        }
      } else {
        return false;
      }
    }

    // And they must be the code path's own: used nowhere but in it and in each other.
    const auto own = [&](const code_t &name, const std::unordered_set<size_t> &own_lines) {
      for (size_t i : lines_using[name]) {
        if (!own_lines.contains(i) && !std::regex_match(lines[i], declaration_line)) {
          return false;
        }
      }
      return true;
    };
    for (const auto &[x, y] : renamed) {
      if (!own(x, own_lines_a) || !own(y, own_lines_b)) {
        return false;
      }
    }
    return true;
  };

  std::unordered_map<code_t, code_t> merged_into;
  std::vector<const arm_t *> kept;
  std::unordered_set<size_t> dropped_lines;
  for (const arm_t &arm : arms) {
    const auto same = std::find_if(kept.begin(), kept.end(), [&](const arm_t *k) { return equivalent(*k, arm); });
    if (same == kept.end()) {
      kept.push_back(&arm);
      continue;
    }
    merged_into[arm.code_path] = (*same)->code_path;
    for (size_t i = arm.header; i < arm.end; i++) {
      dropped_lines.insert(i);
    }
  }
  if (merged_into.empty()) {
    return program;
  }

  const std::regex recirculation("build_recirc_hdr\\((\\d+)\\)");
  std::stringstream out;
  for (size_t i = 0; i < lines.size(); i++) {
    if (dropped_lines.contains(i)) {
      continue;
    }
    std::smatch m;
    if (std::regex_search(lines[i], m, recirculation) && merged_into.contains(m[1].str())) {
      out << m.prefix().str() << "build_recirc_hdr(" << merged_into.at(m[1].str()) << ")" << m.suffix().str() << "\n";
    } else {
      out << lines[i] << "\n";
    }
  }

  // A code path that recirculates again now names the merged one: it may match another itself.
  return merge_identical_recirculation_code_paths(out.str());
}

code_t TofinoSynthesizer::copy_clock_into_cpu_header_once(const code_t &program) {
  // bf-p4c gives each copy of the clock a table in the last stages: one copy ahead of all the paths serves every hand-off.
  const std::regex copy("^\\s*((?:@in_hash \\{ )?hdr\\.cpu\\.(time|time_low) = meta\\.\\2;(?: \\})?)\\s*$");
  const std::regex paths_start("^(\\s*)ingress_port_to_nf_dev\\.apply\\(\\);\\s*$");

  std::vector<code_t> lines;
  std::map<code_t, code_t> copies;
  size_t hand_offs = 0;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    lines.push_back(line);
    std::smatch m;
    if (std::regex_match(line, m, copy)) {
      copies[m[2].str()] = m[1].str();
      hand_offs += m[2].str() == "time";
    }
  }
  if (hand_offs < 2) {
    return program;
  }

  std::stringstream out;
  bool copied = false;
  for (const code_t &line : lines) {
    if (std::regex_match(line, copy)) {
      continue;
    }
    out << line << "\n";
    std::smatch m;
    if (std::regex_match(line, m, paths_start)) {
      for (const auto &[field, statement] : copies) {
        out << m[1].str() << statement << "\n";
      }
      copied = true;
    }
  }
  if (!copied) {
    panic("No start of the packet paths to copy the clock at");
  }
  return out.str();
}

bool TofinoSynthesizer::linked_words_t::has_nearly_full_group(size_t containers_per_group) const {
  return std::any_of(words.begin(), words.end(), [&](const code_t &word) {
    const code_t &group = group_of.at(word);
    return computed_groups.contains(group) && words_in_group.at(group) + MIN_FREE_CONTAINERS_PER_GROUP > containers_per_group;
  });
}

TofinoSynthesizer::linked_words_t TofinoSynthesizer::find_linked_words(const code_t &program) {
  const std::regex block_start("^(?:header|struct) (\\w+) \\{\\s*$");
  const std::regex declaration("^\\s*bit<(\\d+)>\\s+(\\w+);.*$");
  const std::regex statement("^\\s*((?:hdr|meta)\\.[A-Za-z0-9_.]+)(?:\\[\\d+:\\d+\\])? = (.*);\\s*$");
  const std::regex field("(?:hdr|meta)\\.[A-Za-z_][A-Za-z0-9_]*(?:\\.[A-Za-z0-9_]+)?");
  const std::regex call("\\.(?:execute|apply|get)\\(");
  const std::regex arithmetic(" (?:<<|>>|[-+&|^]) ");
  const std::unordered_map<code_t, code_t> prefixes{{"cpu_h", "hdr.cpu."}, {"recirc_h", "hdr.recirc."}, {"synapse_ingress_metadata_t", "meta."}};

  linked_words_t linked;
  std::unordered_map<code_t, code_t> parent;
  std::vector<code_t> computed;
  const std::function<code_t(const code_t &)> root_of = [&](const code_t &name) -> code_t {
    const code_t above = parent.try_emplace(name, name).first->second;
    if (above == name) {
      return name;
    }
    const code_t root = root_of(above);
    parent[name]      = root;
    return root;
  };

  code_t prefix;
  bool in_ingress = false;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    std::smatch m;
    if (std::regex_match(line, m, block_start)) {
      const auto prefix_it = prefixes.find(m[1].str());
      prefix               = prefix_it != prefixes.end() ? prefix_it->second : "";
    } else if (line.rfind("}", 0) == 0) {
      prefix.clear();
      in_ingress = false;
    } else if (line.rfind("control Ingress(", 0) == 0) {
      in_ingress = true;
    } else if (!prefix.empty() && std::regex_match(line, m, declaration) && std::stoul(m[1].str()) == linked_words_t::WIDTH) {
      linked.words.push_back(prefix + m[2].str());
    } else if (in_ingress && std::regex_match(line, m, statement) && !std::regex_search(line, call)) {
      const code_t written = m[1].str();
      const code_t value   = m[2].str();
      for (std::sregex_iterator it(value.begin(), value.end(), field), end; it != end; ++it) {
        const code_t read_root    = root_of(it->str());
        const code_t written_root = root_of(written);
        parent[read_root]         = written_root;
      }
      if (std::regex_search(value, arithmetic)) {
        computed.push_back(written);
      }
    }
  }

  for (const code_t &name : computed) {
    linked.computed_groups.insert(root_of(name));
  }
  for (const code_t &word : linked.words) {
    linked.group_of[word] = root_of(word);
    linked.words_in_group[root_of(word)]++;
  }
  return linked;
}

namespace {

struct called_actions_t {
  std::unordered_set<code_t> names;
  std::unordered_map<code_t, size_t> hash_statement_count_of_action;
};

called_actions_t find_called_actions(const std::vector<code_t> &lines, const std::regex &action_start, const std::regex &call) {
  called_actions_t called;
  code_t action;
  for (const code_t &line : lines) {
    std::smatch m;
    if (std::regex_match(line, m, call)) {
      called.names.insert(m[2].str());
    } else if (std::regex_match(line, m, action_start)) {
      action = m[1].str();
    } else if (line == "  }") {
      action.clear();
    } else if (!action.empty() && line.find("@in_hash") != code_t::npos) {
      called.hash_statement_count_of_action[action]++;
    }
  }
  return called;
}

} // namespace

code_t TofinoSynthesizer::keep_linked_fields_whole(const code_t &program) {
  // bf-p4c cuts a field where a statement slices it inside a byte, and then no ALU adds its pieces: such slices and the
  // copies out of the field go through the hash unit, which has no alignment to keep.
  const code_t field = "(?:hdr|meta)\\.[A-Za-z_]\\w*(?:\\.\\w+)?";
  const std::regex top_bits("^(\\s*" + field + " = )\\(bit<32>\\)\\(?(" + field + ")\\[31:(\\d+)\\]\\)?;\\s*$");
  const std::regex slice("(" + field + ")\\)*\\[(\\d+):(\\d+)\\]");
  const std::regex assignment("^(\\s*)(" + field + " = (.*);)\\s*$");
  const std::regex copy("(?:\\(bit<\\d+>\\))?\\(?(" + field + ")\\)?");
  const std::regex arithmetic(" (?:<<|>>|-|\\+|&|\\||\\^) ");
  const auto inside_a_byte = [](const std::smatch &m) { return (std::stoul(m[2].str()) + 1) % 8 != 0 || std::stoul(m[3].str()) % 8 != 0; };

  std::vector<code_t> lines;
  std::unordered_set<code_t> cut_fields;
  bool in_ingress = false;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    if (line.rfind("control ", 0) == 0) {
      in_ingress = line.rfind("control Ingress(", 0) == 0;
    }
    std::smatch m;
    if (in_ingress && std::regex_match(line, m, top_bits)) {
      line = m[1].str() + m[2].str() + " >> 32w" + m[3].str() + ";";
    }
    if (in_ingress) {
      for (std::sregex_iterator it(line.begin(), line.end(), slice), end; it != end; ++it) {
        if (inside_a_byte(*it)) {
          cut_fields.insert((*it)[1].str());
        }
      }
    }
    lines.push_back(line);
  }

  const std::regex called_action("^  action (\\w+)\\(\\) \\{\\s*$");
  const std::regex call("^(\\s*)(\\w+)\\(\\);\\s*$");
  const called_actions_t called_actions               = find_called_actions(lines, called_action, call);
  const std::unordered_set<code_t> &called            = called_actions.names;
  const std::unordered_map<code_t, size_t> &hashes_in = called_actions.hash_statement_count_of_action;

  std::unordered_map<code_t, std::vector<code_t>> own_actions;
  code_t own_action_code;
  size_t hashes_in_action = 0;
  code_t action;

  std::stringstream out;
  in_ingress = false;
  for (const code_t &line : lines) {
    if (line.rfind("control ", 0) == 0) {
      in_ingress = line.rfind("control Ingress(", 0) == 0;
    }
    std::smatch m;
    if (in_ingress && std::regex_match(line, m, called_action) && called.contains(m[1].str())) {
      action           = m[1].str();
      hashes_in_action = hashes_in.contains(action) ? hashes_in.at(action) : 0;
    }
    if (!in_ingress || !std::regex_match(line, m, assignment)) {
      out << line << "\n";
      if (line == "  }" && !action.empty()) {
        out << (own_action_code.empty() ? "" : "\n") << own_action_code;
        own_action_code.clear();
        action.clear();
      } else if (in_ingress && std::regex_match(line, m, call) && own_actions.contains(m[2].str())) {
        for (const code_t &own_action : own_actions.at(m[2].str())) {
          out << m[1].str() << own_action << "();\n";
        }
      }
      continue;
    }
    const code_t value = m[3].str();
    std::smatch copied;
    bool through_hash = false;
    if (std::regex_match(value, copied, copy)) {
      through_hash = cut_fields.contains(copied[1].str());
    } else if (!std::regex_search(value, arithmetic) && value.find(".execute(") == code_t::npos && value.find(".get(") == code_t::npos) {
      for (std::sregex_iterator it(value.begin(), value.end(), slice), end; it != end; ++it) {
        through_hash = through_hash || inside_a_byte(*it);
      }
    }
    if (!through_hash) {
      out << line << "\n";
      continue;
    }
    const code_t statement = "@in_hash { " + m[2].str() + " }";
    if (!action.empty() && hashes_in_action++ > 0) {
      const code_t own_action = action + "_hash" + std::to_string(hashes_in_action);
      own_actions[action].push_back(own_action);
      own_action_code += "  action " + own_action + "() {\n    " + statement + "\n  }\n\n";
      continue;
    }
    out << m[1].str() << statement << "\n";
  }
  return out.str();
}

code_t TofinoSynthesizer::fit_linked_fields_in_one_group(const code_t &program) {
  // bf-p4c never ends when it slices the fields of a group that nearly fills a container group: merged cpu header
  // fields and whole-container 32-bit header fields leave it a single way.
  const linked_words_t linked = find_linked_words(program);
  std::vector<code_t> computed_header_fields;
  for (const code_t &word : linked.words) {
    if (word.rfind("hdr.", 0) == 0 && linked.computed_groups.contains(linked.group_of.at(word))) {
      computed_header_fields.push_back(word);
    }
  }

  const code_t cpu_prefix = "hdr.cpu.";
  std::unordered_map<code_t, std::unordered_set<code_t>> carried_with;
  for (const auto &[hand_off, fields] : handoff_layout.cpu_symbol_field) {
    for (const auto &[symbol, carried] : fields) {
      for (const auto &[other_symbol, other] : fields) {
        carried_with[carried].insert(other);
      }
    }
  }
  std::vector<std::vector<code_t>> shared_fields;
  std::unordered_map<code_t, code_t> replaced_by;
  code_t container_size_pragmas;
  for (const code_t &word : computed_header_fields) {
    const bool in_cpu_header = word.rfind(cpu_prefix, 0) == 0;
    const code_t name        = word.substr(word.rfind('.') + 1);
    if (in_cpu_header && carried_with.contains(name)) {
      const auto shared_it = std::find_if(shared_fields.begin(), shared_fields.end(), [&](const std::vector<code_t> &sharing) {
        return linked.group_of.at(cpu_prefix + sharing.front()) == linked.group_of.at(word) &&
               std::none_of(sharing.begin(), sharing.end(), [&](const code_t &other) { return carried_with.at(name).contains(other); });
      });
      if (shared_it != shared_fields.end()) {
        shared_it->push_back(name);
        replaced_by.insert({name, shared_it->front()});
        continue;
      }
      shared_fields.push_back({name});
    }
    container_size_pragmas += "@pa_container_size(\"ingress\", \"" + word + "\", " + std::to_string(linked_words_t::WIDTH) + ")\n";
  }

  for (auto &[hand_off, fields] : handoff_layout.cpu_symbol_field) {
    for (auto &[symbol, carried] : fields) {
      if (const auto replaced_it = replaced_by.find(carried); replaced_it != replaced_by.end()) {
        carried = replaced_it->second;
      }
    }
  }
  handoff_layout.cpu_field_padding.clear();

  const std::regex declaration("^\\s*bit<(\\d+)>\\s+(\\w+);.*$");
  const std::regex padding("^\\s*@padding bit<(\\d+)>\\s+(align|pad)_\\w+;\\s*$");
  const std::regex cpu_field("hdr\\.cpu\\.(\\w+)");
  const std::regex bit_or_bool_declaration("^\\s*(?:bit<(\\d+)>|bool)\\s+(\\w+);.*$");
  std::stringstream out;
  bool pragmas_written              = false;
  bool in_cpu_header                = false;
  bits_t offset                     = 0;
  bits_t field_padding              = 0;
  code_t padding_line_of_next_field = "";
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    std::smatch m;
    if (line.rfind("header cpu_h {", 0) == 0) {
      in_cpu_header = true;
    } else if (in_cpu_header && line.rfind("}", 0) == 0) {
      in_cpu_header = false;
    } else if (in_cpu_header && std::regex_match(line, m, padding)) {
      if (m[2].str() == "pad") {
        field_padding              = std::stoul(m[1].str());
        padding_line_of_next_field = line + "\n";
      }
      continue;
    } else if (in_cpu_header && offset < CPU_HEADER_FIXED_BITS && std::regex_match(line, m, declaration)) {
      offset += std::stoul(m[1].str());
    } else if (in_cpu_header && std::regex_match(line, m, bit_or_bool_declaration)) {
      if (replaced_by.contains(m[2].str())) {
        continue;
      }
      const bits_t width = field_padding + (m[1].matched ? std::stoul(m[1].str()) : 1);
      const bits_t pad   = get_cpu_field_pad(offset, width);
      if (pad > 0) {
        out << "  @padding bit<" << pad << "> align_" << handoff_layout.cpu_field_padding.size() << ";\n";
      }
      out << padding_line_of_next_field;
      handoff_layout.cpu_field_padding.push_back(pad);
      offset += pad + width;
      field_padding              = 0;
      padding_line_of_next_field = "";
    }

    if (!pragmas_written && (line.rfind("@pa_", 0) == 0 || line.rfind("control Ingress(", 0) == 0)) {
      out << container_size_pragmas;
      pragmas_written = true;
    }
    size_t copied = 0;
    for (std::sregex_iterator it(line.begin(), line.end(), cpu_field), end; it != end; ++it) {
      const auto replaced_it = replaced_by.find((*it)[1].str());
      out << line.substr(copied, it->position(0) - copied) << (replaced_it != replaced_by.end() ? cpu_prefix + replaced_it->second : it->str());
      copied = it->position(0) + it->length(0);
    }
    out << line.substr(copied) << "\n";
  }
  assert_or_panic(pragmas_written, "No ingress control to size the fields of");
  return out.str();
}

// A decision tree's prediction comes from its table's action data, and copying it into the
// recirculation header afterwards is one more stage at the end of the pass. When the prediction
// only ever goes into one slot of the header, and nothing else writes that slot, the table's action
// writes the slot itself. Writing it ahead of build_recirc_hdr is harmless: on a path that does not
// recirculate the header is never emitted. Not when the tree is consulted in a recirculated pass,
// which still reads the slots the previous pass wrote.
code_t TofinoSynthesizer::write_tree_values_into_recirculation_header(const code_t &program) {
  std::vector<code_t> lines;
  std::stringstream in(program);
  for (code_t line; std::getline(in, line);) {
    lines.push_back(line);
  }

  const std::regex set_value("^(\\s*)action ([A-Za-z0-9_]+_tree)_set_value\\(bit<32> value\\) \\{ ([A-Za-z0-9_]+) = value; \\}\\s*$");
  const std::regex slot_write("hdr\\.recirc\\.([A-Za-z0-9_]+) = ");
  const std::regex copy("^\\s*(?:@in_hash \\{ )?hdr\\.recirc\\.([A-Za-z0-9_]+) = ([A-Za-z0-9_]+);(?: \\})?\\s*$");
  const std::regex recirculated_pass("^(\\s*)if \\(hdr\\.recirc\\.code_path == \\d+\\) \\{\\s*$");

  // The lines of the recirculated passes: the code-path chain.
  size_t chain_first = lines.size();
  size_t chain_last  = lines.size();
  for (size_t i = 0; i < lines.size() && chain_first == lines.size(); i++) {
    std::smatch m;
    if (std::regex_match(lines[i], m, recirculated_pass)) {
      chain_first = i;
      for (size_t j = i + 1; j < lines.size(); j++) {
        if (lines[j] == m[1].str() + "}") {
          chain_last = j;
          break;
        }
      }
    }
  }

  // The prediction each tree table's action writes.
  std::unordered_map<code_t, code_t> table_of_value;
  for (const code_t &line : lines) {
    std::smatch m;
    if (std::regex_match(line, m, set_value)) {
      table_of_value[m[3].str()] = m[2].str();
    }
  }

  // Every write of each slot, and the slots each prediction is copied into.
  std::unordered_map<code_t, size_t> slot_writes;
  std::unordered_map<code_t, std::set<code_t>> slots_of_value;
  std::unordered_map<code_t, size_t> copies_of_value;
  for (const code_t &line : lines) {
    for (std::sregex_iterator it(line.begin(), line.end(), slot_write), end; it != end; ++it) {
      slot_writes[(*it)[1].str()]++;
    }
    std::smatch m;
    if (std::regex_match(line, m, copy) && table_of_value.contains(m[2].str())) {
      slots_of_value[m[2].str()].insert(m[1].str());
      copies_of_value[m[2].str()]++;
    }
  }

  std::unordered_map<code_t, code_t> slot_of_value;
  for (const auto &[value, slots] : slots_of_value) {
    const code_t &slot = *slots.begin();
    if (slots.size() != 1 || slot_writes.at(slot) != copies_of_value.at(value)) {
      continue;
    }
    const code_t apply   = table_of_value.at(value) + ".apply();";
    bool in_recirculated = false;
    for (size_t i = chain_first; i < chain_last && !in_recirculated; i++) {
      in_recirculated = lines[i].find(apply) != code_t::npos;
    }
    if (!in_recirculated) {
      slot_of_value[value] = slot;
    }
  }
  if (slot_of_value.empty()) {
    return program;
  }

  std::stringstream out;
  for (const code_t &line : lines) {
    std::smatch m;
    if (std::regex_match(line, m, copy) && slot_of_value.contains(m[2].str()) && slot_of_value.at(m[2].str()) == m[1].str()) {
      continue;
    }
    if (std::regex_match(line, m, set_value) && slot_of_value.contains(m[3].str())) {
      out << m[1].str() << "action " << m[2].str() << "_set_value(bit<32> value) { " << m[3].str() << " = value; hdr.recirc."
          << slot_of_value.at(m[3].str()) << " = value; }\n";
      continue;
    }
    out << line << "\n";
  }
  return out.str();
}

code_t TofinoSynthesizer::refine_carried_words(const code_t &program) {
  if (carried_slots.empty()) {
    return program;
  }
  // The passes as the program has them: the ingress runs one of its blocks -- the first pass's,
  // or a recirculation code path's -- then the shared runs the block flagged, then the forwarding
  // table; the egress runs the arms of its code path. Each block's compute calls, in textual
  // order, expanded to their actions' statements, give the state words the pass reads before it
  // writes them: what the pass before it left. Nothing else needs the state header to travel.
  std::vector<code_t> lines;
  for (std::stringstream in(program); in.good();) {
    code_t line;
    std::getline(in, line);
    lines.push_back(line);
  }
  static const std::regex action_open(R"(^\s*action (\w+)\(\)\s*\{)");
  static const std::regex assignment(R"(([\w.]+(?:\[\d+:\d+\])?)\s*=\s*([^;]+);)");
  static const std::regex call(R"(^\s*((?:compute|select)_\w+)\(\);\s*$)");
  static const std::regex state_word(R"(hdr\.st\.(s\d+_\d+))");
  std::unordered_map<code_t, std::vector<std::pair<code_t, code_t>>> actions; // Name -> (lhs, rhs) in order.
  {
    std::optional<code_t> current;
    for (const code_t &line : lines) {
      std::smatch m;
      if (std::regex_search(line, m, action_open)) {
        current = m[1].str();
        continue;
      }
      if (current && line.rfind("  }", 0) == 0) {
        current.reset();
        continue;
      }
      if (current) {
        for (std::sregex_iterator it(line.begin(), line.end(), assignment), end; it != end; ++it) {
          actions[*current].emplace_back((*it)[1].str(), (*it)[2].str());
        }
      }
    }
  }
  const auto words_of = [&](const code_t &text) {
    std::set<code_t> words;
    for (std::sregex_iterator it(text.begin(), text.end(), state_word), end; it != end; ++it) {
      words.insert((*it)[1].str());
    }
    return words;
  };
  const auto find_line = [&](size_t from, size_t to, const std::function<bool(const code_t &)> &pred) -> std::optional<size_t> {
    for (size_t i = from; i < to; i++) {
      if (pred(lines[i])) {
        return i;
      }
    }
    return std::nullopt;
  };
  const auto starts_with                = [](const code_t &prefix) { return [prefix](const code_t &line) { return line.rfind(prefix, 0) == 0; }; };
  const std::optional<size_t> ingress   = find_line(0, lines.size(), starts_with("control Ingress("));
  const std::optional<size_t> ingress_d = find_line(0, lines.size(), starts_with("control IngressDeparser("));
  const std::optional<size_t> egress    = find_line(0, lines.size(), starts_with("control Egress("));
  const std::optional<size_t> egress_d  = find_line(0, lines.size(), starts_with("control EgressDeparser("));
  assert_or_panic(ingress && ingress_d && egress && egress_d, "The program's controls were not found");

  std::set<code_t> carried; // Read before written by some pass.
  const auto read_before_write = [&](const std::vector<code_t> &calls) {
    std::set<code_t> written;
    for (const code_t &action : calls) {
      auto action_it = actions.find(action);
      if (action_it == actions.end()) {
        continue;
      }
      for (const auto &[lhs, rhs] : action_it->second) {
        for (const code_t &word : words_of(rhs)) {
          if (!written.contains(word)) {
            carried.insert(word);
          }
        }
        for (const code_t &word : words_of(lhs)) {
          written.insert(word);
        }
      }
    }
  };
  const auto calls_in = [&](size_t from, size_t to) {
    std::vector<code_t> calls;
    for (size_t i = from; i < to; i++) {
      std::smatch m;
      if (std::regex_match(lines[i], m, call)) {
        calls.push_back(m[1].str());
      }
    }
    return calls;
  };

  // Ingress: the recirculation blocks, then the first pass's else, then the shared runs up to the
  // forwarding table (they follow whichever block set their flag: appended to every block).
  {
    static const std::regex recirc_open(R"(if \(hdr\.recirc\.code_path == (\d+)\))");
    static const std::regex shared_open(R"(^\s*if \(meta\.shared_run_\d+ == 1\))");
    std::vector<size_t> recirc_blocks;
    for (size_t i = *ingress; i < *ingress_d; i++) {
      if (std::regex_search(lines[i], recirc_open)) {
        recirc_blocks.push_back(i);
      }
    }
    const std::optional<size_t> first_else = find_line(*ingress, *ingress_d, [](const code_t &line) { return line == "    } else {"; });
    const std::optional<size_t> forwarding =
        find_line(*ingress, *ingress_d, [](const code_t &line) { return line.find("forwarding_tbl.apply();") != code_t::npos; });
    assert_or_panic(first_else && forwarding, "The ingress apply block's shape was not recognized");
    const std::optional<size_t> shared =
        find_line(*first_else, *forwarding, [&](const code_t &line) { return std::regex_search(line, shared_open); });
    const size_t chain_end         = shared ? *shared : *forwarding;
    const std::vector<code_t> tail = calls_in(chain_end, *forwarding);
    for (size_t b = 0; b < recirc_blocks.size(); b++) {
      const size_t end       = b + 1 < recirc_blocks.size() ? recirc_blocks[b + 1] : *first_else;
      std::vector<code_t> cs = calls_in(recirc_blocks[b], end);
      cs.insert(cs.end(), tail.begin(), tail.end());
      read_before_write(cs);
    }
    std::vector<code_t> first = calls_in(*first_else, chain_end);
    first.insert(first.end(), tail.begin(), tail.end());
    read_before_write(first);
  }
  // Egress: the calls under each code path, by the conditions enclosing them.
  {
    static const std::regex if_open(R"(^(\s*)(?:\} else )?if \((.*)\) \{\s*$)");
    static const std::regex code_path(R"(code_path == (\d+))");
    struct frame_t {
      size_t indent;
      std::set<int> paths; // Empty: every path.
    };
    std::vector<frame_t> stack;
    std::map<int, std::vector<code_t>> arms;
    for (size_t i = *egress; i < *egress_d; i++) {
      const code_t &line = lines[i];
      std::smatch m;
      if (std::regex_match(line, m, if_open)) {
        std::set<int> paths;
        const code_t condition = m[2].str();
        for (std::sregex_iterator it(condition.begin(), condition.end(), code_path), end; it != end; ++it) {
          paths.insert(std::stoi((*it)[1].str()));
        }
        stack.push_back({m[1].str().size(), paths});
        continue;
      }
      const size_t indent = line.find_first_not_of(' ');
      if (indent != code_t::npos && line[indent] == '}' && !stack.empty() && indent == stack.back().indent) {
        stack.pop_back();
        if (line.find('{') != code_t::npos) {
          stack.push_back({indent, {}}); // } else {
        }
        continue;
      }
      if (std::regex_match(line, m, call)) {
        std::set<int> active;
        bool any = false;
        for (const frame_t &frame : stack) {
          if (frame.paths.empty()) {
            continue;
          }
          if (!any) {
            active = frame.paths;
            any    = true;
          } else {
            std::set<int> both;
            std::set_intersection(active.begin(), active.end(), frame.paths.begin(), frame.paths.end(), std::inserter(both, both.begin()));
            active = both;
          }
        }
        if (!any) {
          active = {-1}; // Unconditional: every arm.
        }
        for (const int arm : active) {
          arms[arm].push_back(m[1].str());
        }
      }
    }
    std::vector<code_t> common = arms.count(-1) ? arms.at(-1) : std::vector<code_t>{};
    for (const auto &[arm, calls] : arms) {
      if (arm < 0) {
        continue;
      }
      std::vector<code_t> cs = calls;
      cs.insert(cs.end(), common.begin(), common.end());
      read_before_write(cs);
    }
    if (arms.size() == 1 && arms.count(-1)) {
      read_before_write(common);
    }
  }
  // A hand-off's words travel to the controller: carried whatever the passes read.
  for (const auto &[node, words] : handoff_layout.symbol_word) {
    for (const auto &[symbol, word] : words) {
      carried.insert(word);
    }
  }

  std::set<code_t> moved;
  for (const code_t &stem : carried_slots) {
    if (!carried.contains(stem)) {
      moved.insert(stem);
    }
  }
  if (moved.empty()) {
    return program;
  }
  if (Walk::enabled()) {
    std::cerr << "[homes] " << moved.size() << " of " << carried_slots.size()
              << " carried words are read by no pass before it writes them: scratch\n";
  }
  for (const code_t &stem : moved) {
    carried_slots.erase(stem);
    scratch_slots.insert(stem);
  }
  std::erase_if(handoff_layout.state_words, [&](const auto &word) { return moved.contains(word.first); });
  // The text: the words' names, and their declarations from one header to the other.
  code_t out;
  bool in_state = false, in_scratch = false;
  bool scratch_declared = program.find("header scratch_h {") != code_t::npos;
  for (code_t line : lines) {
    for (const code_t &stem : moved) {
      for (size_t at = line.find("hdr.st." + stem); at != code_t::npos; at = line.find("hdr.st." + stem, at + 1)) {
        const size_t after = at + 7 + stem.size();
        if (after < line.size() && (std::isalnum(line[after]) || line[after] == '_')) {
          continue;
        }
        line.replace(at, 7, "hdr.sc.");
      }
    }
    if (line == "header state_h {") {
      in_state = true;
    } else if (line == "header scratch_h {") {
      in_scratch = true;
    } else if (line == "}") {
      if (in_state) {
        in_state = false;
        out += line + "\n";
        if (!scratch_declared) {
          out += "\n// The chain's temporaries: header fields for the same reason, but nothing crosses a cut in\n";
          out += "// them, so the header is valid inside a pass only and invalidated before every deparser: it\n";
          out += "// never travels with the packet, whose bytes on the recirculation ports are the throughput.\n";
          out += "header scratch_h {\n";
          for (const code_t &stem : moved) {
            out += "  bit<32> " + stem + ";\n";
          }
          out += "}\n";
        }
        continue;
      }
      if (in_scratch) {
        in_scratch = false;
        for (const code_t &stem : moved) {
          out += "  bit<32> " + stem + ";\n";
        }
      }
    } else if (in_state) {
      bool is_moved = false;
      for (const code_t &stem : moved) {
        is_moved |= line == "  bit<32> " + stem + ";";
      }
      if (is_moved) {
        continue;
      }
    }
    out += line + "\n";
  }
  if (!scratch_declared) {
    // The planner found no scratch word, so the header's plumbing was not written: the struct
    // members, and the validity around each apply block (see synthesize).
    code_t plumbed;
    std::optional<code_t> control; // "Ingress" / "Egress" while inside its apply block.
    for (std::stringstream in(out); in.good();) {
      code_t line;
      std::getline(in, line);
      if (!in.good() && line.empty()) {
        break;
      }
      if (line == "  state_h st;") {
        plumbed += line + "\n  scratch_h sc;\n";
        continue;
      }
      if (line.rfind("control Ingress(", 0) == 0) {
        control = "Ingress";
      } else if (line.rfind("control Egress(", 0) == 0) {
        control = "Egress";
      } else if (line.rfind("control ", 0) == 0 || line.rfind("parser ", 0) == 0) {
        control.reset();
      }
      if (control && line == "  apply {") {
        plumbed += line + "\n    hdr.sc.setValid();\n";
        continue;
      }
      if (control && line == "  }") {
        plumbed += "    hdr.sc.setInvalid();\n" + line + "\n";
        control.reset();
        continue;
      }
      plumbed += line + "\n";
    }
    out = plumbed;
  }
  return out;
}

bool TofinoSynthesizer::called_before(const DS_ID &a, const DS_ID &b) const {
  const Pipeline &pipeline = target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().pipeline;
  const int stage_a        = pipeline.get_placed_stage(a);
  const int stage_b        = pipeline.get_placed_stage(b);
  if (stage_a != stage_b) {
    return stage_a < stage_b;
  }
  return !overwrites_loop_state(a) && overwrites_loop_state(b);
}

std::vector<code_t> TofinoSynthesizer::shared_run_calls(const shared_run_t &run) const {
  const TofinoContext *tofino_ctx = target_ep->get_ctx().get_target_ctx<TofinoContext>();
  std::vector<code_t> calls;
  for (const DS_ID &action : run.actions) {
    if (compute_action_folded(action)) {
      continue;
    }
    const std::vector<code_t> action_calls = compute_action_calls(tofino_ctx, action);
    calls.insert(calls.end(), action_calls.begin(), action_calls.end());
  }
  return calls;
}

namespace {

code_t arithmetic_code(klee::ref<klee::Expr> value, const std::vector<code_t> &operands) {
  switch (value->getKind()) {
  case klee::Expr::Add:
    return operands[0] + " + " + operands[1];
  case klee::Expr::Sub:
    return operands[0] + " - " + operands[1];
  case klee::Expr::Mul:
    return operands[0] + " * " + operands[1];
  case klee::Expr::UDiv:
  case klee::Expr::SDiv:
    return operands[0] + " / " + operands[1];
  case klee::Expr::URem:
  case klee::Expr::SRem:
    return operands[0] + " % " + operands[1];
  case klee::Expr::And:
    return operands[0] + " & " + operands[1];
  case klee::Expr::Or:
    return operands[0] + " | " + operands[1];
  case klee::Expr::Xor:
    return operands[0] + " ^ " + operands[1];
  case klee::Expr::Not:
    return "~" + operands[0];
  case klee::Expr::Shl:
    return operands[0] + " << " + operands[1];
  case klee::Expr::LShr:
  case klee::Expr::AShr:
    return operands[0] + " >> " + operands[1];
  default:
    panic("Not an arithmetic operation: %s", expr_to_string(value).c_str());
  }
}

// rotl(a, n) = a[w-1-n:0] ++ a[w-1:w-n] on a plain field.
code_t rotation_code(const code_t &a, u32 n, bits_t width) {
  if (n == 0) {
    return a;
  }
  return a + "[" + std::to_string(width - 1 - n) + ":0] ++ " + a + "[" + std::to_string(width - 1) + ":" + std::to_string(width - n) + "]";
}

} // namespace

// The run of consecutive compute steps starting at `first` is emitted here, all at once: one
// bare action per ComputeAction, in stage order, holding the assignments of every op it took
// (from any step of the run), so each value is computed after its producers and before its
// consumers whatever the steps' order in the plan. Later steps of the run then emit nothing.
void TofinoSynthesizer::emit_compute_run(const EP *ep, const EPNode *first) {
  using compute_operand_t = TofinoModuleFactory::compute_operand_t;

  struct op_emission_t {
    DS_ID action_id;
    std::string op_id;
    code_t statement; // Empty for an aliased value (already held elsewhere).
    bool in_hash;
    bool hash_rotate = false; // A rotate by a non-byte amount: only the hash unit can do it.
  };
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();

  // (time >> k) with k >= 16: the data plane keeps time as ingress_mac_tstamp[47:16] (32 bits
  // of 2^16 ns units, see the parser), so the value is meta.time >> (k - 16); that remaining
  // shift, when `value` is such a shift.
  // With k < 16 the value needs the clock's low bits as well (fine_clock_code), and the result is
  // negative: the 32 bits kept of it are the low ones, what an NF counting 32-bit ticks reads.
  const auto time_shift = [&](klee::ref<klee::Expr> value) -> std::optional<i64> {
    if (value->getKind() != klee::Expr::LShr || !is_constant(value->getKid(1))) {
      return {};
    }
    const std::optional<var_t> var = ingress_vars.get(value->getKid(0));
    if (!var || (var->name != "meta.time" && var->name != EGRESS_TIME)) {
      return {};
    }
    const u64 shift = solver_toolbox.value_from_expr(value->getKid(1));
    return static_cast<i64>(shift) - 16;
  };

  // 1. The steps of the run.
  const std::vector<const EPNode *> steps = compute_run_steps(first);

  if (steps.empty() || emitted_compute_steps.contains(first)) {
    return; // Emitted with an earlier step of this run.
  }
  emitted_compute_steps.insert(steps.begin(), steps.end());

  // Ops that reuse another path's action (TofinoContext::reuse_compute_op): nothing to declare
  // or compute here, their output is the original's variable, but the shared action is called
  // from this branch too.
  std::unordered_set<std::string> reused_op_ids;
  std::vector<DS_ID> reused_actions;

  // The ops of this run, by id: a move (TofinoContext::get_compute_moves) anchored on one of
  // them is this run's to emit, first.
  const auto op_ids_of = [](const Module *module) {
    std::vector<std::string> ids;
    const auto add_operands = [&ids](const std::vector<compute_operand_t> &operands) {
      for (const compute_operand_t &operand : operands) {
        ids.push_back(operand.op_id);
      }
    };
    switch (module->get_type()) {
    case ModuleType::Tofino_ArithmeticOp: {
      const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
      ids.push_back(op->get_op_id());
      add_operands(op->get_operands());
    } break;
    case ModuleType::Tofino_RotateLeft: {
      const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
      ids.push_back(rot->get_op_id());
      add_operands(rot->get_operands());
    } break;
    case ModuleType::Tofino_RotateLeftShifts: {
      const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
      ids.push_back(rot->get_shl_op_id());
      ids.push_back(rot->get_shr_op_id());
      ids.push_back(rot->get_or_op_id());
      add_operands(rot->get_operands());
    } break;
    case ModuleType::Tofino_If: {
      add_operands(dynamic_cast<const Tofino::If *>(module)->get_materialized_operands());
    } break;
    default:
      break;
    }
    return ids;
  };
  std::unordered_set<std::string> run_op_ids;
  for (const EPNode *step : steps) {
    for (const std::string &op_id : op_ids_of(step->get_module())) {
      run_op_ids.insert(op_id);
    }
  }

  std::unordered_set<std::string> run_before;
  for (const EPNode *before = first->get_prev(); before; before = before->get_prev()) {
    const Module *module = before->get_module();
    for (const std::string &op_id : module ? op_ids_of(module) : std::vector<std::string>{}) {
      const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id);
      if (reuse && !tofino_ctx->is_own_path_reuse(op_id)) {
        run_before.insert(reuse->op.id);
      }
    }
  }

  // 2. Every op gets its output variable first, so the statements can refer to each other's
  // results whatever the order.
  std::vector<op_emission_t> ops;
  std::unordered_map<std::string, var_t> out_vars; // By op id.

  // Both idempotent by name: a shared op's variable is declared by whichever path is emitted
  // first, and found by the other.
  const auto existing_out_var = [&](const std::string &op_id) -> std::optional<var_t> {
    return ingress_vars.get((in_egress ? "eg_md." : "meta.") + op_id + "_out");
  };
  // A value's slot of the state header (plan_value_homes), declared on this path if not yet.
  const auto slot_var = [&](const std::string &op_id, klee::ref<klee::Expr> expr) -> std::optional<var_t> {
    auto found_it = slot_fields.find(op_id);
    if (found_it == slot_fields.end()) {
      return {};
    }
    var_t var         = found_it->second;
    var.expr          = expr.isNull() ? var.expr : expr;
    var.original_expr = var.expr; // Not a slice of anything: is_slice() compares the two, and a null one crashes.
    if (!var.expr.isNull()) {
      if (const std::optional<var_t> existing = ingress_vars.get(var.expr)) {
        if (existing->name == var.name) {
          out_vars.insert({op_id, *existing});
          return *existing;
        }
      }
    }
    ingress_vars.insert_back(var, /*allow_duplicates=*/true);
    out_vars.insert({op_id, var});
    return var;
  };
  const auto out_var = [&](const std::string &op_id, klee::ref<klee::Expr> expr, bool transient = false) -> var_t {
    if (const std::optional<var_t> slot = slot_var(op_id, expr)) {
      return *slot;
    }
    if (const std::optional<var_t> existing = existing_out_var(op_id)) {
      out_vars.insert({op_id, *existing});
      return *existing;
    }
    var_t var     = alloc_var(op_id + "_out", expr, EXACT_NAME | IS_INGRESS_METADATA | SKIP_STACK_ALLOC);
    var.transient = transient;
    ingress_vars.insert_back(var);
    declare_var_in_ingress_metadata(var);
    out_vars.insert({op_id, var});
    return var;
  };
  const auto out_var_sized = [&](const std::string &op_id, bits_t width) -> var_t {
    if (const std::optional<var_t> slot = slot_var(op_id, nullptr)) {
      return *slot;
    }
    if (const std::optional<var_t> existing = existing_out_var(op_id)) {
      out_vars.insert({op_id, *existing});
      return *existing;
    }
    var_t var     = alloc_var(op_id + "_out", width, EXACT_NAME | IS_INGRESS_METADATA | SKIP_STACK_ALLOC);
    var.transient = true;
    ingress_vars.insert_back(var);
    declare_var_in_ingress_metadata(var);
    out_vars.insert({op_id, var});
    return var;
  };
  // The variable of a shift of the clock: the 32-bit time the data plane keeps, shifted by the
  // rest (see time_shift), whatever the width of the symbol. Idempotent by name, like out_var.
  const auto time_shift_out_var = [&](const std::string &op_id, klee::ref<klee::Expr> out) -> var_t {
    if (const std::optional<var_t> slot = slot_var(op_id, out)) {
      return *slot;
    }
    const code_t name = (in_egress ? "eg_md." : "meta.") + op_id + "_out";
    if (const std::optional<var_t> existing = ingress_vars.get(name)) {
      out_vars.insert({op_id, *existing});
      return *existing;
    }
    const var_t var(name, out, 32, false, false, false);
    ingress_vars.insert_back(var);
    declare_var_in_ingress_metadata(var);
    out_vars.insert({op_id, var});
    return var;
  };
  // An op whose output was unified with another path's symbol writes that symbol's variable
  // (declared here if that path has not been emitted yet); its own symbol is another name for it.
  const auto bind_output_alias = [&](const std::string &op_id, klee::ref<klee::Expr> module_out) -> bool {
    const std::optional<klee::ref<klee::Expr>> theirs = tofino_ctx->get_output_alias(op_id);
    if (!theirs) {
      return false;
    }
    const std::optional<std::string> producer = tofino_ctx->get_producer(*theirs);
    assert(producer && "An output alias to a symbol no op produces");
    const var_t var = out_var(*producer, *theirs);
    out_vars.insert({op_id, var});
    if (!module_out.isNull()) {
      var_t alias(var.name, module_out, std::min<bits_t>(var.size, module_out->getWidth()), false, var.is_header_field, false);
      alias.holds_bytes = var.holds_bytes;
      ingress_vars.insert_back(alias, /*allow_duplicates=*/true);
    }
    return true;
  };
  // Whether an op's value is computed by an action this run calls anyway: its output was unified
  // with another path's value, and that value's op is in one of the actions reused here. The
  // step would run twice (the hand ladder's path B ran its first round step next to the shared
  // chain's), so its own statement is not emitted.
  const auto computed_by_a_called_action = [&](const std::string &op_id) -> bool {
    const std::optional<klee::ref<klee::Expr>> theirs = tofino_ctx->get_output_alias(op_id);
    if (!theirs) {
      return false;
    }
    const std::optional<std::string> producer = tofino_ctx->get_producer(*theirs);
    if (!producer) {
      return false;
    }
    for (const DS_ID &action_id : reused_actions) {
      const Tofino::ComputeAction *action = dynamic_cast<const Tofino::ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action_id));
      for (const compute_op_t &op : action->ops) {
        if (op.id == *producer) {
          return true;
        }
      }
    }
    return false;
  };
  // A reused op: its variable is the original's (declared here if the original's path has not
  // been emitted yet), and the module's own output symbol is another name for it.
  const auto bind_reused = [&](const std::string &op_id, klee::ref<klee::Expr> module_out) -> bool {
    const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id);
    if (!reuse) {
      return false;
    }
    const compute_op_t &original = reuse->op;
    const bool shifts_time       = original.fn.rfind("op_", 0) == 0 && !original.args.empty() && time_shift(original.args.at(0)).has_value();
    const bool is_operand        = original.out.isNull() && original.fn != "shl" && original.fn != "shr";
    var_t var                    = shifts_time              ? time_shift_out_var(original.id, original.out)
                                   : !original.out.isNull() ? out_var(original.id, original.out)
                                   : is_operand             ? out_var(original.id, original.args.at(0), /*transient=*/true)
                                                            : out_var_sized(original.id, original.width);
    out_vars.insert({op_id, var});
    if (!module_out.isNull()) {
      var_t alias(var.name, module_out, std::min<bits_t>(var.size, module_out->getWidth()), false, var.is_header_field, false);
      alias.holds_bytes = var.holds_bytes;
      ingress_vars.insert_back(alias, /*allow_duplicates=*/true);
    }
    reused_op_ids.insert(op_id);
    // An action of another path is called here and declared with that path; one of this very
    // path (the op named a value computed by a rotate's operand) is this run's own.
    if (!tofino_ctx->is_own_path_reuse(op_id) && std::find(reused_actions.begin(), reused_actions.end(), reuse->action) == reused_actions.end()) {
      reused_actions.push_back(reuse->action);
    }
    return true;
  };
  // The right-hand side of each operand's definition, transpiled before its variable exists.
  //
  // out_var -> alloc_var registers the variable keyed on the very expression it computes, and the
  // statements are emitted in a second pass over the steps, by which point the lookup finds that
  // variable and the definition comes out as `X = X`. Measured: 88 values -- every
  // rotate operand, i.e. a whole hash chain -- were never computed, so the chain evaluated to
  // zero. Transpiling here is also the correct scope: only earlier steps
  // have been declared, and an operand can only depend on those.
  std::unordered_map<std::string, code_t> out_var_rhs; // By op id.

  // What the placed op `op_id` reads now: an operand a shape match rewrote to a shared field
  // (TofinoContext::rewrite_compute_op) is transpiled as that field.
  const auto rw = [&](const std::string &op_id, klee::ref<klee::Expr> expr) { return tofino_ctx->apply_rewrites(op_id, expr); };
  // The code computing an operand. A zero-extension of the top bits of a field as wide as the
  // result, (bit<32>)(f[31:16]), comes out as f >> 16: the cast is a deposit of a rotated source
  // with a constant fill, which Tofino 2 refuses once a hash-unit rotate has cut the destination
  // into slices; the shift is one plain ALU op.
  // Whether the placed op `op_id` of `action_id` is computed by the hash unit (emitted in @in_hash).
  const auto op_in_hash = [&](const DS_ID &action_id, const std::string &op_id) -> bool {
    const Tofino::ComputeAction *action = dynamic_cast<const Tofino::ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action_id));
    if (!action) {
      return false;
    }
    for (const compute_op_t &op : action->ops) {
      if (op.id == op_id) {
        return op.in_hash;
      }
    }
    return false;
  };
  const auto operand_rhs = [&](const compute_operand_t &operand) -> code_t {
    klee::ref<klee::Expr> expr = rw(operand.op_id, operand.expr);
    const code_t code          = transpiler.transpile(expr);
    if (expr->getKind() != klee::Expr::ZExt || op_in_hash(operand.action_id, operand.op_id)) {
      return code; // The hash unit takes the cast as it is.
    }
    static const std::regex top_slice(R"(^\(bit<(\d+)>\)\(([A-Za-z_][\w.]*)\[(\d+):(\d+)\]\)$)");
    std::smatch m;
    if (!std::regex_match(code, m, top_slice)) {
      return code;
    }
    const bits_t width               = std::stoul(m[1]);
    const bits_t hi                  = std::stoul(m[3]);
    const bits_t lo                  = std::stoul(m[4]);
    const std::optional<var_t> field = ingress_vars.get(m[2].str());
    if (!field || field->size != width || hi + 1 != width || lo == 0) {
      return code;
    }
    return m[2].str() + " >> " + std::to_string(lo);
  };
  const auto computed_operands = [&](const std::vector<compute_operand_t> &operands) {
    for (const compute_operand_t &operand : operands) {
      if (bind_reused(operand.op_id, nullptr)) {
        continue;
      }
      // A value some field holds already needs no computing -- unless the operand is a load by
      // the hash unit, whose whole point is the copy of that field into a slot of the chain. The
      // slot is the chain's alone: it is not registered under the value's expression, or a
      // header write or a condition elsewhere would find the slot for that value and tie its own
      // metadata to the chain's cluster with an ALU op.
      // An operand with a slot of its own is computed into it for the same reason as an op's
      // value above: the planner's word pairs hold only if the statements read the words it chose.
      if (op_in_hash(operand.action_id, operand.op_id)) {
        out_var_rhs[operand.op_id] = operand_rhs(operand);
        out_var_sized(operand.op_id, operand.expr->getWidth());
      } else if (slot_fields.contains(operand.op_id) || !ingress_vars.get(operand.expr)) {
        out_var_rhs[operand.op_id] = operand_rhs(operand);
        out_var(operand.op_id, operand.expr, /*transient=*/true);
      }
    }
  };
  // The code reading `expr` as an operand: the variable computed for it in this run, else the
  // plain value (a constant or a variable).
  const auto operand_code = [&](klee::ref<klee::Expr> expr, const std::vector<compute_operand_t> &operands) -> code_t {
    for (const compute_operand_t &operand : operands) {
      if (solver_toolbox.are_exprs_always_equal(operand.expr, expr) || solver_toolbox.are_exprs_always_equal(rw(operand.op_id, operand.expr), expr)) {
        auto found_it = out_vars.find(operand.op_id);
        if (found_it != out_vars.end()) {
          return found_it->second.name;
        }
      }
    }
    return transpiler.transpile(expr);
  };
  const auto computed_operand_statements = [&](const std::vector<compute_operand_t> &operands) {
    for (const compute_operand_t &operand : operands) {
      auto found_it = out_vars.find(operand.op_id);
      if (found_it == out_vars.end() || reused_op_ids.contains(operand.op_id)) {
        continue; // Held elsewhere already.
      }
      const auto rhs_it = out_var_rhs.find(operand.op_id);
      const code_t rhs  = rhs_it != out_var_rhs.end() ? rhs_it->second : operand_rhs(operand);
      ops.push_back({operand.action_id, operand.op_id, found_it->second.name + " = " + rhs + ";", op_in_hash(operand.action_id, operand.op_id)});
    }
  };

  // The moves this run owns: the shared field, declared here if its producer's path has not
  // been emitted yet, takes the plain value, ahead of everything the run computes.
  for (const compute_move_t &move : tofino_ctx->get_compute_moves()) {
    if (!run_op_ids.contains(move.anchor)) {
      continue;
    }
    const std::optional<std::string> producer = tofino_ctx->get_producer(move.to);
    assert(producer && "A move into a field no op produces");
    const var_t to_var = out_var(*producer, move.to);
    ops.push_back({move.action, move.op_id, to_var.name + " = " + transpiler.transpile(move.from) + ";", op_in_hash(move.action, move.op_id)});
  }

  for (const EPNode *step : steps) {
    const Module *module = step->get_module();
    switch (module->get_type()) {
    case ModuleType::Tofino_ArithmeticOp: {
      const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
      computed_operands(op->get_operands());
      if (bind_reused(op->get_op_id(), op->get_out()) || bind_output_alias(op->get_op_id(), op->get_out())) {
        break;
      }
      if (time_shift(op->get_value())) {
        time_shift_out_var(op->get_op_id(), op->get_out());
        break;
      }
      // Another module may already hold this very value (e.g. a register's returned new
      // value); the result is then just another name for it. Unless the action is shared with
      // another path, which calls it for this very op and reads its variable -- or the value has
      // a slot of the state header: the planner chose that slot knowing which words the op reads
      // and which read it (plan_value_homes), and a reader sent to another word that happens to
      // hold the same value would take it at a rotation the planner never saw.
      const bool planned = slot_fields.contains(op->get_op_id());
      if (std::optional<var_t> held =
              tofino_ctx->is_shared_compute_action(op->get_action_id()) || planned ? std::nullopt : ingress_vars.get(op->get_value())) {
        var_t alias(held->name, op->get_out(), std::min<bits_t>(held->size, op->get_out()->getWidth()), false, held->is_header_field, false);
        alias.holds_bytes = held->holds_bytes;
        ingress_vars.insert_back(alias, /*allow_duplicates=*/true);
        continue;
      }
      out_var(op->get_op_id(), op->get_out());
    } break;
    case ModuleType::Tofino_RotateLeft: {
      const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
      computed_operands(rot->get_operands());
      if (bind_reused(rot->get_op_id(), rot->get_out()) || bind_output_alias(rot->get_op_id(), rot->get_out())) {
        break;
      }
      out_var(rot->get_op_id(), rot->get_out());
    } break;
    case ModuleType::Tofino_RotateLeftShifts: {
      const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
      computed_operands(rot->get_operands());
      if (!bind_reused(rot->get_shl_op_id(), nullptr)) {
        out_var_sized(rot->get_shl_op_id(), rot->get_out()->getWidth());
      }
      if (!bind_reused(rot->get_shr_op_id(), nullptr)) {
        out_var_sized(rot->get_shr_op_id(), rot->get_out()->getWidth());
      }
      if (!bind_reused(rot->get_or_op_id(), rot->get_out()) && !bind_output_alias(rot->get_or_op_id(), rot->get_out())) {
        out_var(rot->get_or_op_id(), rot->get_out());
      }
    } break;
    case ModuleType::Tofino_If: {
      computed_operands(dynamic_cast<const Tofino::If *>(module)->get_materialized_operands());
    } break;
    default:
      panic("Not a compute step: %s", module->get_name().c_str());
    }
  }

  // 3. The statements.
  for (const EPNode *step : steps) {
    const Module *module = step->get_module();
    switch (module->get_type()) {
    case ModuleType::Tofino_ArithmeticOp: {
      const Tofino::ArithmeticOp *op = dynamic_cast<const Tofino::ArithmeticOp *>(module);
      computed_operand_statements(op->get_operands());
      auto found_it = out_vars.find(op->get_op_id());
      if (found_it == out_vars.end() || reused_op_ids.contains(op->get_op_id()) || computed_by_a_called_action(op->get_op_id())) {
        continue; // Aliased, or computed by another path's action.
      }
      if (const std::optional<i64> shift = time_shift(op->get_value()); shift && *shift < 0) {
        ops.push_back(
            {op->get_action_id(), op->get_op_id(), found_it->second.name + " = " + fine_clock_code(*shift + 16, 32) + ";", /*in_hash=*/true});
        break;
      }
      if (const std::optional<i64> shift = time_shift(op->get_value())) {
        // The copy of the clock reads it through the hash unit: an ALU
        // op reading the intrinsic's metadata field counts one PHV source per slice once the hash
        // chain the clock feeds has cut its destination into slices (Tofino::copies_clock).
        const code_t time = in_egress ? EGRESS_TIME : "meta.time";
        const code_t rhs  = *shift == 0 ? time : time + " >> " + std::to_string(*shift);
        ops.push_back({op->get_action_id(), op->get_op_id(), found_it->second.name + " = " + rhs + ";", *shift == 0});
        break;
      }
      std::vector<code_t> operands;
      for (unsigned i = 0; i < op->get_value()->getNumKids(); i++) {
        operands.push_back(operand_code(rw(op->get_op_id(), op->get_value()->getKid(i)), op->get_operands()));
      }
      ops.push_back({op->get_action_id(), op->get_op_id(), found_it->second.name + " = " + arithmetic_code(op->get_value(), operands) + ";",
                     op_in_hash(op->get_action_id(), op->get_op_id())});
    } break;
    case ModuleType::Tofino_RotateLeft: {
      const Tofino::RotateLeft *rot = dynamic_cast<const Tofino::RotateLeft *>(module);
      computed_operand_statements(rot->get_operands());
      if (reused_op_ids.contains(rot->get_op_id()) || computed_by_a_called_action(rot->get_op_id())) {
        continue; // Computed by another path's action.
      }
      const var_t &out          = out_vars.at(rot->get_op_id());
      const bits_t width        = rot->get_out()->getWidth();
      const u32 n               = rot->get_amount();
      klee::ref<klee::Expr> x_r = rw(rot->get_op_id(), rot->get_x());
      if (is_constant(x_r)) {
        // Rotating a constant is a constant.
        const u64 x    = solver_toolbox.value_from_expr(x_r);
        const u64 mask = (width == 64) ? ~0ull : ((1ull << width) - 1);
        const u64 r    = n == 0 ? x : (((x << n) | (x >> (width - n))) & mask);
        ops.push_back({rot->get_action_id(), rot->get_op_id(), out.name + " = " + std::to_string(width) + "w" + std::to_string(r) + ";", false});
        break;
      }
      const code_t a = operand_code(x_r, rot->get_operands());
      // A concat rotate cuts its operand's container. Remember which values that happens to, so a
      // later copy of one into a deparsed header field can be routed through the hash unit while
      // the uncut ones stay ordinary moves -- each @in_hash costs hash-distribution units, and
      // only three 32-bit ones fit per stage, so wrapping indiscriminately buys PHV with stages.
      cut_values.insert(a);
      ops.push_back({rot->get_action_id(), rot->get_op_id(), out.name + " = " + rotation_code(a, n, width) + ";", rot->uses_hash_unit(),
                     rot->uses_hash_unit()});
    } break;
    case ModuleType::Tofino_RotateLeftShifts: {
      const Tofino::RotateLeftShifts *rot = dynamic_cast<const Tofino::RotateLeftShifts *>(module);
      computed_operand_statements(rot->get_operands());
      const bits_t width = rot->get_out()->getWidth();
      const u32 n        = rot->get_amount();
      const code_t a     = operand_code(rw(rot->get_or_op_id(), rot->get_x()), rot->get_operands());
      const var_t &shl   = out_vars.at(rot->get_shl_op_id());
      const var_t &shr   = out_vars.at(rot->get_shr_op_id());
      const var_t &out   = out_vars.at(rot->get_or_op_id());
      if (!reused_op_ids.contains(rot->get_shl_op_id())) {
        ops.push_back({rot->get_shl_action_id(), rot->get_shl_op_id(), shl.name + " = " + a + " << " + std::to_string(n) + ";", false});
      }
      if (!reused_op_ids.contains(rot->get_shr_op_id())) {
        ops.push_back({rot->get_shr_action_id(), rot->get_shr_op_id(), shr.name + " = " + a + " >> " + std::to_string(width - n) + ";", false});
      }
      if (!reused_op_ids.contains(rot->get_or_op_id())) {
        ops.push_back({rot->get_or_action_id(), rot->get_or_op_id(), out.name + " = " + shl.name + " | " + shr.name + ";", false});
      }
    } break;
    case ModuleType::Tofino_If: {
      computed_operand_statements(dynamic_cast<const Tofino::If *>(module)->get_materialized_operands());
    } break;
    default:
      break;
    }
  }

  // 3b. A chain of xors leaving the chain through the hash unit is one hash op: xor is
  // associative, a hash-unit op reads as many words as it likes, and a chain of them costs a
  // level and two hash-distribution units a link.
  // An intermediate folds into its reader when nothing else
  // reads it: no other statement here, no module after the run.
  {
    static const std::regex xor_chain(R"(^([\w.]+) = ([\w.\[\]:]+(?: \^ [\w.\[\]:]+)*);$)");
    const auto symbols_of = [&](const std::string &op_id) -> std::vector<std::string> {
      std::vector<std::string> names;
      for (const EPNode *step : steps) {
        const Module *module = step->get_module();
        if (module->get_type() != ModuleType::Tofino_ArithmeticOp || dynamic_cast<const Tofino::ArithmeticOp *>(module)->get_op_id() != op_id) {
          continue;
        }
        if (const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(module->get_node())) {
          for (const symbol_t &symbol : call->get_local_symbols().get()) {
            names.push_back(symbol.name);
          }
        }
      }
      return names;
    };
    const auto read_after_the_run = [&](const std::vector<std::string> &names) -> bool {
      std::vector<const EPNode *> pending(steps.back()->get_children().begin(), steps.back()->get_children().end());
      while (!pending.empty()) {
        const EPNode *ep_node = pending.back();
        pending.pop_back();
        if (const Module *module = ep_node->get_module()) {
          Symbols used = module->get_node() ? module->get_node()->get_used_symbols() : Symbols();
          if (module->get_type() == ModuleType::Tofino_SendToController) {
            for (const symbol_t &symbol : dynamic_cast<const Tofino::SendToController *>(module)->get_symbols().get()) {
              used.add(symbol);
            }
          }
          for (const std::string &name : names) {
            if (used.has(name)) {
              return true;
            }
          }
        }
        pending.insert(pending.end(), ep_node->get_children().begin(), ep_node->get_children().end());
      }
      return false;
    };
    for (size_t i = 0; i < ops.size(); i++) {
      std::smatch m;
      if (!ops[i].in_hash || !std::regex_match(ops[i].statement, m, xor_chain) || m[2].str().find(" ^ ") == std::string::npos) {
        continue;
      }
      const code_t out = m[1].str();
      if (is_state_word(out)) {
        continue; // A state word: the chain reads it.
      }
      size_t reader = ops.size();
      size_t reads  = 0;
      for (size_t j = 0; j < ops.size(); j++) {
        if (j == i) {
          continue;
        }
        const code_t &s = ops[j].statement;
        for (size_t at = s.find(out); at != std::string::npos; at = s.find(out, at + out.size())) {
          const bool whole = (at == 0 || !(std::isalnum(s[at - 1]) || s[at - 1] == '_' || s[at - 1] == '.')) &&
                             (at + out.size() >= s.size() || !(std::isalnum(s[at + out.size()]) || s[at + out.size()] == '_'));
          if (whole) {
            reads++;
            reader = j;
          }
        }
      }
      if (reads != 1 || !ops[reader].in_hash || !std::regex_match(ops[reader].statement, xor_chain) || read_after_the_run(symbols_of(ops[i].op_id))) {
        continue;
      }
      code_t &target  = ops[reader].statement;
      const size_t at = target.find(out);
      target.replace(at, out.size(), m[2].str());
      ops.erase(ops.begin() + i);
      i = (size_t)-1; // Start over: a folded reader may fold on.
    }
  }

  // 4. One bare action per ComputeAction, in stage order, its ops in the order they were
  // appended (the data structure's), called from the apply block in that same order.
  std::vector<DS_ID> action_ids;
  if (Walk::enabled()) {
    // The words a statement reads must be the ones the planner chose for the op: its word pairs
    // hold only then. A difference here is an emitter lookup the planner did not foresee.
    static const std::regex word(R"(hdr\.s[tc]\.s\d+_\d+)");
    for (const op_emission_t &op : ops) {
      auto planned_it = planned_source_ops.find(op.op_id);
      if (planned_it == planned_source_ops.end() || op.statement.empty() || op.in_hash) {
        continue;
      }
      const size_t eq = op.statement.find(" = ");
      // Resolved here rather than where the sources were recorded: slots are handed out as the
      // walk proceeds, so a name taken at record time can name a slot the op no longer has.
      std::set<code_t> emitted, planned;
      for (const code_t &id : planned_it->second) {
        auto slot_it = slot_fields.find(id);
        if (slot_it != slot_fields.end()) {
          planned.insert(slot_it->second.name);
        }
      }
      for (std::sregex_iterator it(op.statement.begin() + (eq == std::string::npos ? 0 : eq), op.statement.end(), word), end; it != end; ++it) {
        emitted.insert(it->str());
      }
      auto own_it      = slot_fields.find(op.op_id);
      const code_t own = own_it != slot_fields.end() ? own_it->second.name : "";
      // A word the statement reads that the planner did not expect is the dangerous direction:
      // the planner believes that word is free and may hand it to another value while this one
      // still needs it. The other direction only holds a word longer than it must.
      std::set<code_t> unexpected;
      std::set_difference(emitted.begin(), emitted.end(), planned.begin(), planned.end(), std::inserter(unexpected, unexpected.begin()));
      if (emitted != planned || (eq != std::string::npos && !own.empty() && op.statement.substr(0, eq) != own)) {
        std::cerr << "[homes] " << (unexpected.empty() ? "conservative" : "mismatch") << " " << op.op_id << " planned " << own << " <-";
        for (const code_t &name : planned) {
          std::cerr << " " << name;
        }
        std::cerr << " | emitted: " << op.statement;
        std::cerr << " | the planner's sources:";
        for (const code_t &id : planned_it->second) {
          auto slot_it = slot_fields.find(id);
          std::cerr << " " << id << "->" << (slot_it == slot_fields.end() ? code_t("(no slot)") : slot_it->second.name);
        }
        std::cerr << "\n";
      }
    }
  }
  for (const op_emission_t &op : ops) {
    if (std::find(action_ids.begin(), action_ids.end(), op.action_id) == action_ids.end()) {
      action_ids.push_back(op.action_id);
    }
  }
  for (const DS_ID &action_id : reused_actions) {
    if (std::find(action_ids.begin(), action_ids.end(), action_id) == action_ids.end()) {
      action_ids.push_back(action_id);
    }
  }
  std::stable_sort(action_ids.begin(), action_ids.end(), [this](const DS_ID &a, const DS_ID &b) { return called_before(a, b); });

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  // A site of a shared run: the run's actions are declared here when they are this path's, but
  // called once, at the run's join (plan_shared_runs). The chain's first action marks the site:
  // the flag the join tests, or the marker the ladder splits the block at.
  std::unordered_set<DS_ID> hoisted;
  const auto site_runs_it = shared_runs_by_site.find(first);
  if (site_runs_it != shared_runs_by_site.end()) {
    for (const size_t r : site_runs_it->second) {
      hoisted.insert(shared_runs[r].actions.begin(), shared_runs[r].actions.end());
    }
  }

  for (const DS_ID &action_id : action_ids) {
    const Tofino::ComputeAction *action = dynamic_cast<const Tofino::ComputeAction *>(tofino_ctx->get_data_structures().get_ds_from_id(action_id));
    assert(action && "Compute step placed outside a ComputeAction");

    const bool hoist = hoisted.contains(action_id);
    if (hoist) {
      for (const size_t r : site_runs_it->second) {
        const shared_run_t &run = shared_runs[r];
        // The first of the run's actions this site calls: a block may call a part of the run.
        const auto first_called = std::find_if(action_ids.begin(), action_ids.end(), [&](const DS_ID &id) {
          return std::find(run.actions.begin(), run.actions.end(), id) != run.actions.end();
        });
        if (!run.callers.empty()) {
          // An arm merging blocks that call different parts of the run: the ladder interleaves each
          // block with the calls, so every call this block makes marks where it splits.
          ingress_apply.indent();
          ingress_apply << "// @shared-run " << (i64)r << " @ " << action_id << "\n";
          continue;
        }
        const bool partial_callers = run.after_passes;
        if (partial_callers ? (first_called == action_ids.end() || *first_called != action_id) : run.actions.front() != action_id) {
          continue;
        }
        if (run.before_join) {
          continue; // called ahead of the If
        }
        ingress_apply.indent();
        if (!run.flag.empty()) {
          ingress_apply << run.flag << " = 1;\n";
        } else {
          ingress_apply << "// @shared-run " << (i64)r << "\n";
        }
      }
    }

    if (std::find(reused_actions.begin(), reused_actions.end(), action_id) != reused_actions.end()) {
      // Another path's action, declared with that path (before or after this one: declarations
      // and the apply block are separate sections). Called here with the same spill into
      // one-@in_hash companions its declaration makes, derived from the action's ops.
      const bool declared = action_statements.contains(action_id);
      if (!hoist && !declared) {
        calls_before_declaration.insert(action_id);
      }
      if (!hoist && (!declared || !compute_action_folded(action_id))) {
        // The part of the action this run runs: its reused ops, by the ids the original path gave
        // them. The rest is the other path's, and does not run here.
        std::unordered_set<std::string> canonical;
        for (const std::string &op_id : reused_op_ids) {
          if (const std::optional<compute_reuse_t> reuse = tofino_ctx->get_compute_reuse(op_id)) {
            canonical.insert(reuse->op.id);
          }
        }
        const size_t ops_run_before = std::erase_if(canonical, [&](const std::string &id) { return run_before.contains(id); });
        if (ops_run_before > 0 && canonical.empty()) {
          continue;
        }
        std::vector<compute_op_t> part;
        std::vector<std::string> part_ids;
        for (const compute_op_t &op : action->ops) {
          if (canonical.contains(op.id)) {
            part.push_back(op);
            part_ids.push_back(op.id);
          }
        }
        code_t name = action_id;
        if (!part.empty() && part.size() < action->ops.size()) {
          std::vector<std::vector<std::string>> &parts = action_variants[action_id];
          const auto part_it                           = std::find(parts.begin(), parts.end(), part_ids);
          const size_t k                               = part_it - parts.begin();
          if (part_it == parts.end()) {
            parts.push_back(part_ids);
          }
          name = action_id + "_v" + std::to_string(k);
        } else {
          part = action->ops;
        }
        for (const code_t &call : action_calls(name, part)) {
          ingress_apply.indent();
          ingress_apply << call << "\n";
        }
      }
      continue;
    }

    declared_ds.insert(action_id);

    // This path's action: its statements, kept for the variants other paths call in part
    // (emit_action_variants), declared here and called unless a shared run calls it at its join.
    // A statement touching no state word is an ALU statement, whatever the op's kind: the hash
    // unit's point is to keep an outside value or a hash-unit output off the chain's sliced
    // cluster, and a statement between metadata and carried fields touches that cluster nowhere.
    // So is a statement whose outside operand is a packet header field, unless it is a rotate
    // only the hash unit can do or it touches metadata too: a parsed field next to a chain value
    // is an ALU operand the compiler takes, and reading it through the hash unit only spends hash-distribution units and stages.
    // What does tie such a field to the cluster is an ALU copy of it into metadata, which the
    // bloom keys (hashed in the register's execute) and the device (read through the hash unit)
    // avoid. The plan still counts these as hash ops: the model is the search's, this the P4's.
    // A field a rewrite writes from a computed value stays a hash-unit read (rewritten_packet_bytes):
    // read on the ALU it would join the cluster, and the rewrite's source with it.
    static const std::regex top_bits_cast(R"(\(bit<32>\)\((hdr\.[\w.]+)\[31:16\]\))");
    static const std::regex packet_field_name(R"(hdr\.hdr\d+\.data\d+)");
    const auto reads_a_rewritten_field = [&](const code_t &s) -> bool {
      for (std::sregex_iterator it(s.begin(), s.end(), packet_field_name), end; it != end; ++it) {
        const code_t name = it->str();
        for (const auto &[chunk, fields] : hdr_fields_by_hdr) {
          const auto ranges_it = rewritten_packet_bytes.find(chunk);
          if (ranges_it == rewritten_packet_bytes.end()) {
            continue;
          }
          for (const hdr_field_t &field : fields) {
            if (field.name != name) {
              continue;
            }
            for (const auto &[from, to] : ranges_it->second) {
              if (from < field.offset + field.width / 8 && field.offset < to) {
                return true;
              }
            }
          }
        }
      }
      return false;
    };
    std::unordered_map<std::string, action_statement_t> &statements = action_statements[action_id];
    for (const op_emission_t &emission : ops) {
      if (emission.action_id != action_id || emission.statement.empty()) {
        continue;
      }
      const code_t &s            = emission.statement;
      const bool state_word      = s.find("hdr.st.") != code_t::npos || s.find("hdr.sc.") != code_t::npos;
      const bool packet_field    = s.find("hdr.hdr") != code_t::npos;
      const bool metadata        = s.find("meta.") != code_t::npos || s.find("eg_md.") != code_t::npos || s.find("_intr_md") != code_t::npos;
      const bool alu_packet_read = packet_field && !metadata && !emission.hash_rotate && !reads_a_rewritten_field(s);
      bool in_hash               = emission.in_hash && state_word && !alu_packet_read;
      code_t statement           = s;
      if (emission.in_hash && !in_hash) {
        // On the ALU a cast of a field's top bits is a shift (operand_rhs), not a deposit.
        statement = std::regex_replace(statement, top_bits_cast, "$1 >> 16");
      }
      statements[emission.op_id] = {statement, in_hash};
    }
    action_in_egress[action_id] = in_egress;
    if (statements.empty()) {
      continue;
    }
    declare_compute_action(ingress, action_id, action->ops, statements);
    if (!hoist) {
      for (const code_t &call : action_calls(action_id, action->ops)) {
        ingress_apply.indent();
        ingress_apply << call << "\n";
      }
    }
  }

  for (const DS_ID &action_id : action_ids) {
    declared_ds.insert(action_id);
  }
}

EPVisitor::Action TofinoSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::Divide *node) {
  const DS_ID reg_id          = node->get_reg_id();
  klee::ref<klee::Expr> denom = node->get_denominator();
  const u64 numer             = node->get_numerator();
  klee::ref<klee::Expr> quot  = node->get_quotient();

  const Register *reg = get_tofino_ds<Register>(ep, reg_id);

  coder_t &ingress       = get(MARKER_INGRESS_CONTROL);
  coder_t &ingress_apply = get(MARKER_INGRESS_CONTROL_APPLY);

  const code_t value_type = Transpiler::type_from_size(reg->value_size);
  const code_t index_type = Transpiler::type_from_size(reg->index_size);

  const var_t denom_var = alloc_var(reg_id + "_denom", denom, SKIP_STACK_ALLOC | EXACT_NAME | IS_INGRESS_METADATA);
  declare_var_in_ingress_metadata(denom_var);

  const code_t math_unit = reg_id + "_mu";
  const code_t action    = reg_id + "_calc";

  ingress.indent();
  ingress << "MathUnit<" << value_type << ">(MathOp_t.DIV, " << numer << ") " << math_unit << ";\n";

  transpile_register_decl(reg);

  ingress.indent();
  ingress << "RegisterAction<" << value_type << ", " << index_type << ", " << value_type << ">(" << reg_id << ") " << action << " = {\n";
  ingress.inc();
  ingress.indent();
  ingress << "void apply(inout " << value_type << " value, out " << value_type << " out_value) {\n";
  ingress.inc();
  ingress.indent();
  ingress << "value = " << math_unit << ".execute(" << denom_var.name << ");\n";
  ingress.indent();
  ingress << "out_value = value;\n";
  ingress.dec();
  ingress.indent();
  ingress << "}\n";
  ingress.dec();
  ingress.indent();
  ingress << "};\n";
  ingress << "\n";

  ingress_apply.indent();
  ingress_apply << denom_var.name << " = " << transpiler.transpile(denom) << ";\n";

  const var_t quot_var = alloc_var("quotient", quot);
  quot_var.declare(ingress_apply, action + ".execute(0)");

  return EPVisitor::Action::doChildren;
}

void TofinoSynthesizer::dbg_vars() const {
  std::cerr << "================== Stack =================== \n";
  for (const Stack &stack : ingress_vars.get_all()) {
    std::cerr << "------------------------------------------\n";
    for (const var_t &var : stack.get_all()) {
      std::cerr << var.name;
      if (var.is_bool()) {
        std::cerr << " (bool)";
      }
      if (var.is_header_field) {
        std::cerr << " (header)";
      }
      std::cerr << ": ";
      std::cerr << expr_to_string(var.expr, true);
      std::cerr << "\n";
    }
  }
  std::cerr << "============================================ \n";

  std::cerr << "================== Headers ================= \n";
  for (const var_t &var : hdr_vars.get_all()) {
    std::cerr << var.name;
    if (var.is_bool()) {
      std::cerr << " (bool)";
    }
    if (var.is_header_field) {
      std::cerr << " (header)";
    }
    std::cerr << ": ";
    std::cerr << expr_to_string(var.expr, true);
    std::cerr << "\n";
  }
  std::cerr << "======================================== \n";
}

void TofinoSynthesizer::log(const EPNode *node) const {
  std::cerr << "[TofinoSynthesizer] ";
  EPVisitor::log(node);
}

} // namespace Tofino
} // namespace LibSynapse