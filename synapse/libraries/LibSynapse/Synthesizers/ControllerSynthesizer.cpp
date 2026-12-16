#include <LibSynapse/Synthesizers/ControllerSynthesizer.h>
#include <LibSynapse/Modules/x86/x86.h>
#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/Modules/Tofino/VectorTableLookup.h>

#include <array>
#include <iomanip>
#include <sstream>

namespace LibSynapse {
namespace Controller {

namespace {

using LibCore::bytes_in_expr;
using LibCore::dbg_mode_active;
using LibCore::expr_to_string;
using LibCore::get_unique_symbolic_reads;
using LibCore::is_constant;
using LibCore::is_constant_signed;
using LibCore::match_endian_swap_pattern;
using LibCore::simplify;
using LibCore::solver_toolbox;
using LibCore::symbolic_reads_t;

using LibBDD::Call;
using LibBDD::call_t;

using LibSynapse::Tofino::DS;
using LibSynapse::Tofino::DS_ID;
using LibSynapse::Tofino::TNA;
using LibSynapse::Tofino::tofino_port_t;
using LibSynapse::Tofino::tofino_recirculation_port_t;
using LibSynapse::Tofino::TofinoContext;

constexpr const char *const TEMPLATE_FILENAME = "controller.template.cpp";

constexpr const char *const MARKER_STATE_FIELDS           = "STATE_FIELDS";
constexpr const char *const MARKER_STATE_MEMBER_INIT_LIST = "STATE_MEMBER_INIT_LIST";
constexpr const char *const MARKER_NF_INIT                = "NF_INIT";
constexpr const char *const MARKER_NF_EXIT                = "NF_EXIT";
constexpr const char *const MARKER_NF_ARGS                = "NF_ARGS";
constexpr const char *const MARKER_NF_USER_SIGNAL_HANDLER = "NF_USER_SIGNAL_HANDLER";
constexpr const char *const MARKER_NF_PROCESS             = "NF_PROCESS";
constexpr const char *const MARKER_NF_PROCESS_PROLOGUE    = "NF_PROCESS_PROLOGUE";
constexpr const char *const MARKER_CPU_HDR_EXTRA          = "CPU_HDR_EXTRA";

template <class T> std::unordered_set<const T *> get_tofino_ds_from_obj(const EP *ep, addr_t obj) {
  const Context &ctx              = ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();

  std::unordered_set<const T *> ds_matches;
  for (const DS *ds : tofino_ctx->get_data_structures().get_ds(obj)) {
    const T *ds_match = dynamic_cast<const T *>(ds);
    if (ds_match) {
      ds_matches.insert(ds_match);
    }
  }

  assert(!ds_matches.empty() && "No DS matches");
  return ds_matches;
}

template <class T> const T *get_unique_tofino_ds_from_obj(const EP *ep, addr_t obj) {
  const Context &ctx              = ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();

  std::unordered_set<const T *> ds_matches;
  for (const DS *ds : tofino_ctx->get_data_structures().get_ds(obj)) {
    const T *ds_match = dynamic_cast<const T *>(ds);
    if (ds_match) {
      ds_matches.insert(ds_match);
    }
  }

  assert(!ds_matches.empty() && "No DS matches");
  assert(ds_matches.size() == 1 && "Multiple DS matches");
  return *ds_matches.begin();
}

template <class T> const T *get_tofino_ds(const EP *ep, DS_ID id) {
  const Context &ctx              = ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  const DS *ds                    = tofino_ctx->get_data_structures().get_ds_from_id(id);
  assert(ds && "DS not found");
  return dynamic_cast<const T *>(ds);
}

time_ns_t get_expiration_time(const Context &ctx) {
  const std::optional<expiration_data_t> expiration_data = ctx.get_expiration_data();
  assert_or_panic(expiration_data.has_value(), "Expiration data not found");
  return expiration_data->expiration_time;
}

} // namespace

ControllerSynthesizer::Transpiler::Transpiler(const ControllerSynthesizer *_synthesizer) : synthesizer(_synthesizer) {}

code_t ControllerSynthesizer::Transpiler::transpile(klee::ref<klee::Expr> expr, transpiler_opt_t opt) {
  loaded_opt = opt;

  if (LibCore::dbg_mode_active) {
    std::cerr << "Transpiling: " << expr_to_string(expr) << "\n";
  }
  expr = simplify(expr);
  if (LibCore::dbg_mode_active) {
    std::cerr << "Simplified:  " << expr_to_string(expr) << "\n";
  }

  coders.emplace();
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> endian_swap_target;

  if (is_constant(expr)) {
    assert(expr->getWidth() <= 64 && "Unsupported constant width");
    u64 value = solver_toolbox.value_from_expr(expr);
    coder << value;
    if (value > (1ull << 31)) {
      if (!is_constant_signed(expr)) {
        coder << "U";
      }
      coder << "LL";
    }
  } else if (match_endian_swap_pattern(expr, endian_swap_target)) {
    bits_t size = endian_swap_target->getWidth();
    if (size == 16) {
      coder << "bswap16(" << transpile(endian_swap_target, loaded_opt) << ")";
    } else if (size == 32) {
      coder << "bswap32(" << transpile(endian_swap_target, loaded_opt) << ")";
    } else {
      panic("FIXME: incompatible endian swap size %d", size);
    }
  } else {
    // A visitor skips what it already visited, so each expression gets a fresh one.
    Transpiler visitor(synthesizer);
    visitor.loaded_opt = loaded_opt;
    visitor.coders.emplace();
    visitor.visit(expr);
    coder << visitor.coders.top().dump();
  }

  code_t code = coder.dump();
  coders.pop();

  assert(!code.empty() && "Empty code");
  return code;
}

code_t ControllerSynthesizer::Transpiler::type_from_size(bits_t size) {
  code_t type;

  switch (size) {
  case 1:
    type = "bool";
    break;
  case 8:
    type = "u8";
    break;
  case 16:
    type = "u16";
    break;
  case 32:
    type = "u32";
    break;
  case 64:
    type = "u64";
    break;
  default:
    panic("Unknown type (size=%u)", size);
  }

  return type;
}

code_t ControllerSynthesizer::Transpiler::type_from_expr(klee::ref<klee::Expr> expr) {
  // A value's type: the narrowest native one holding its bits (a 48-bit result lives in a u64;
  // the code truncating into it masks, see visitExtract).
  const bits_t width = expr->getWidth();
  assert(width >= 1 && width <= 64 && "Unsupported value width");
  return width == 1 ? "bool" : type_from_size(width <= 8 ? 8 : width <= 16 ? 16 : width <= 32 ? 32 : 64);
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitRead(const klee::ReadExpr &e) {
  klee::ref<klee::Expr> expr = const_cast<klee::ReadExpr *>(&e);

  coder_t &coder = coders.top();

  // A one-byte value, read as visitConcat reads a wider one.
  if (std::optional<ControllerSynthesizer::var_t> var = synthesizer->vars.get(expr, loaded_opt)) {
    if (var->is_ptr) {
      coder << "*(" << type_from_size(expr->getWidth()) << "*)" << var->name;
    } else if (var->is_buffer) {
      coder << "(" << type_from_size(expr->getWidth()) << ")" << var->name << ".get(0, " << expr->getWidth() / 8 << ")";
    } else {
      coder << var->name;
    }
    return Action::skipChildren();
  }

  std::cerr << expr_to_string(expr) << "\n";
  synthesizer->dbg_vars();

  panic("TODO: visitRead (%s)", expr_to_string(expr).c_str());
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitNotOptimized(const klee::NotOptimizedExpr &e) {
  panic("TODO: visitNotOptimized");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSelect(const klee::SelectExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> cond     = e.getKid(0);
  klee::ref<klee::Expr> on_true  = e.getKid(1);
  klee::ref<klee::Expr> on_false = e.getKid(2);

  coder << "((" << transpile(cond, loaded_opt) << ")";
  coder << " ? (" << transpile(on_true, loaded_opt) << ")";
  coder << " : (" << transpile(on_false, loaded_opt) << "))";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitConcat(const klee::ConcatExpr &e) {
  klee::ref<klee::Expr> expr = const_cast<klee::ConcatExpr *>(&e);
  coder_t &coder             = coders.top();

  // Bytes of a buffer in network order (the NF byte-swapped its little-endian read): the
  // swap of that read.
  const std::optional<LibCore::consecutive_bytes_t> bytes = LibCore::get_consecutive_bytes(expr);
  if (bytes && bytes->network_order && (expr->getWidth() == 16 || expr->getWidth() == 32)) {
    klee::ref<klee::Expr> little_endian;
    for (klee::ref<klee::Expr> byte : bytes->bytes) {
      little_endian = little_endian.isNull() ? byte : solver_toolbox.exprBuilder->Concat(byte, little_endian);
    }
    coder << (expr->getWidth() == 16 ? "bswap16(" : "bswap32(") << transpile(little_endian, loaded_opt) << ")";
    return Action::skipChildren();
  }

  if (std::optional<ControllerSynthesizer::var_t> var = synthesizer->vars.get(expr, loaded_opt)) {
    if (var->is_ptr) {
      coder << "*(" << type_from_size(expr->getWidth()) << "*)";
      coder << var->name;
    } else if (var->is_buffer) {
      coder << "(" << type_from_size(expr->getWidth()) << ")";
      coder << var->name << ".get(";
      coder << "0, ";
      coder << expr->getWidth() / 8;
      coder << ")";
    } else {
      coder << var->name;
    }

    return Action::skipChildren();
  }

  std::cerr << expr_to_string(expr) << "\n";
  synthesizer->dbg_vars();

  panic("TODO: visitConcat: %s", expr_to_string(expr).c_str());
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitExtract(const klee::ExtractExpr &e) {
  klee::ref<klee::Expr> expr = const_cast<klee::ExtractExpr *>(&e);
  coder_t &coder             = coders.top();

  if (std::optional<ControllerSynthesizer::var_t> var = synthesizer->vars.get(expr, loaded_opt)) {
    coder << var->name;
    return Action::skipChildren();
  }

  const bits_t width        = e.width;
  const bits_t offset       = e.offset;
  klee::ref<klee::Expr> arg = e.expr;

  const bool native_width = width == 1 || width == 8 || width == 16 || width == 32 || width == 64;
  if (width != arg->getWidth()) {
    coder << "(";
    coder << type_from_expr(expr);
    coder << ")";
    coder << "(";
  }

  coder << "(";
  coder << transpile(arg);
  coder << ")";

  if (offset > 0) {
    coder << ">>";
    coder << offset;
  }

  if (width != arg->getWidth()) {
    coder << ")";
    if (!native_width) {
      // The cast alone doesn't truncate to `width` bits.
      coder << " & " << ((1ull << width) - 1) << "ull";
    }
  }

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitZExt(const klee::ZExtExpr &e) {
  klee::ref<klee::Expr> arg = e.getKid(0);
  coder_t &coder            = coders.top();

  coder << "(";
  coder << type_from_expr(arg);
  coder << ")";
  coder << "(";
  coder << transpile(arg, loaded_opt);
  coder << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSExt(const klee::SExtExpr &e) {
  panic("TODO: visitSExt");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitAdd(const klee::AddExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " + ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSub(const klee::SubExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " - ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitMul(const klee::MulExpr &e) {
  panic("TODO: visitMul");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitUDiv(const klee::UDivExpr &e) {
  panic("TODO: visitUDiv");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSDiv(const klee::SDivExpr &e) {
  panic("TODO: visitSDiv");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitURem(const klee::URemExpr &e) {
  panic("TODO: visitURem");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSRem(const klee::SRemExpr &e) {
  panic("TODO: visitSRem");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitNot(const klee::NotExpr &e) {
  panic("TODO: visitNot");
  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitAnd(const klee::AndExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " & ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitOr(const klee::OrExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " | ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitXor(const klee::XorExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " ^ ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitShl(const klee::ShlExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " << ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitLShr(const klee::LShrExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " >> ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitAShr(const klee::AShrExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  // Arithmetic shift: cast the left operand to signed so the sign bit propagates.
  const bits_t w           = lhs->getWidth();
  const bits_t std_w       = w <= 8 ? 8 : w <= 16 ? 16 : w <= 32 ? 32 : 64;
  const code_t signed_type = "int" + std::to_string(std_w) + "_t";
  coder << "((" << signed_type << ")(" << transpile(lhs, loaded_opt) << "))";
  coder << " >> ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitEq(const klee::EqExpr &e) {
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

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " == ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitNe(const klee::NeExpr &e) {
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

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " != ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitUlt(const klee::UltExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " < ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitUle(const klee::UleExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " <= ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitUgt(const klee::UgtExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " > ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitUge(const klee::UgeExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " >= ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSlt(const klee::SltExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " < ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSle(const klee::SleExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " <= ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSgt(const klee::SgtExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " > ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

klee::ExprVisitor::Action ControllerSynthesizer::Transpiler::visitSge(const klee::SgeExpr &e) {
  coder_t &coder = coders.top();

  klee::ref<klee::Expr> lhs = e.getKid(0);
  klee::ref<klee::Expr> rhs = e.getKid(1);

  coder << "(" << transpile(lhs, loaded_opt) << ")";
  coder << " >= ";
  coder << "(" << transpile(rhs, loaded_opt) << ")";

  return Action::skipChildren();
}

code_t ControllerSynthesizer::var_t::get_slice(bits_t offset, bits_t size, transpiler_opt_t opt) const {
  assert(offset + size <= expr->getWidth() && "Out of bounds");

  coder_t coder;

  if (is_header && (opt & TRANSPILER_OPT_INVERT_HEADERS)) {
    offset = expr->getWidth() - (offset + size);
  }

  if (is_ptr) {
    coder << "*(";
    coder << Transpiler::type_from_size(size);
    coder << "*)(";
    coder << name;
    coder << " + ";
    coder << offset / 8;
    coder << ")";
  } else if (is_buffer) {
    coder << "(";
    coder << Transpiler::type_from_size(size);
    coder << ")";
    coder << name << ".get(";
    coder << offset / 8;
    coder << ", ";
    coder << size / 8;
    coder << ")";
  } else {
    // The mask as an unsigned 64-bit literal: `(1 << size) - 1` overflowed at 32 bits, and a
    // decimal literal past the signed range is ill-formed.
    std::stringstream mask;
    mask << "0x" << std::hex << (size >= 64 ? ~0ull : ((1ull << size) - 1)) << "ull";
    if (offset > 0) {
      coder << "(";
      coder << name;
      coder << ">>";
      coder << offset;
      coder << ") & ";
      coder << mask.str();
    } else {
      coder << name;
      coder << " & ";
      coder << mask.str();
    }
  }

  return coder.dump();
}

code_t ControllerSynthesizer::var_t::get_stem() const {
  size_t pos = name.find_last_of('.');
  if (pos == std::string::npos) {
    return name;
  }

  return name.substr(pos);
}

void ControllerSynthesizer::Stack::push(const var_t &var) {
  if (names.find(var.name) == names.end()) {
    frames.push_back(var);
    names.insert(var.name);
  }
}

void ControllerSynthesizer::Stack::push(const Stack &stack) {
  for (const var_t &var : stack.frames) {
    push(var);
  }
}

void ControllerSynthesizer::Stack::clear() {
  frames.clear();
  names.clear();
}

std::optional<ControllerSynthesizer::var_t> ControllerSynthesizer::Stack::get_exact(klee::ref<klee::Expr> expr) const {
  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;
    if (solver_toolbox.are_exprs_always_equal(var.expr, expr)) {
      return var;
    }
  }

  return {};
}

std::optional<ControllerSynthesizer::var_t> ControllerSynthesizer::Stack::get(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const {
  if (std::optional<var_t> var = get_exact(expr)) {
    return var;
  }

  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;

    bits_t expr_size = expr->getWidth();
    bits_t var_size  = var.expr->getWidth();

    if (expr_size > var_size) {
      continue;
    }

    for (bits_t offset = 0; offset + expr_size <= var_size; offset += 8) {
      klee::ref<klee::Expr> var_slice = solver_toolbox.exprBuilder->Extract(var.expr, offset, expr_size);

      if (solver_toolbox.are_exprs_always_equal(var_slice, expr)) {
        const var_t out_var = {
            .name      = var.get_slice(offset, expr_size, opt),
            .expr      = var_slice,
            .addr      = std::nullopt,
            .is_ptr    = false,
            .is_buffer = false,
            .is_header = false,
        };

        return out_var;
      }
    }
  }
  return {};
}

std::optional<ControllerSynthesizer::var_t> ControllerSynthesizer::Stack::get_by_addr(addr_t addr) const {
  for (auto var_it = frames.rbegin(); var_it != frames.rend(); var_it++) {
    const var_t &var = *var_it;
    if (var.addr.has_value() && var.addr.value() == addr) {
      return var;
    }
  }

  return {};
}

std::vector<ControllerSynthesizer::var_t> ControllerSynthesizer::Stack::get_all() const { return frames; }

void ControllerSynthesizer::Stacks::push() { stacks.emplace_back(); }

void ControllerSynthesizer::Stacks::pop() { stacks.pop_back(); }

void ControllerSynthesizer::Stacks::insert_front(const var_t &var) { stacks.front().push(var); }
void ControllerSynthesizer::Stacks::insert_front(const Stack &stack) { stacks.front().push(stack); }

void ControllerSynthesizer::Stacks::insert_back(const var_t &var) { stacks.back().push(var); }
void ControllerSynthesizer::Stacks::insert_back(const Stack &stack) { stacks.back().push(stack); }

ControllerSynthesizer::Stack ControllerSynthesizer::Stacks::squash() const {
  Stack squashed;
  for (const Stack &stack : stacks) {
    squashed.push(stack);
  }
  return squashed;
}

std::optional<ControllerSynthesizer::var_t> ControllerSynthesizer::Stacks::get(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get_exact(expr)) {
      return var;
    }
  }

  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get(expr, opt)) {
      return var;
    }
  }

  return {};
}

std::optional<ControllerSynthesizer::var_t> ControllerSynthesizer::Stacks::get_by_addr(addr_t addr) const {
  for (auto stack_it = stacks.rbegin(); stack_it != stacks.rend(); stack_it++) {
    if (std::optional<var_t> var = stack_it->get_by_addr(addr)) {
      return var;
    }
  }

  return {};
}

void ControllerSynthesizer::Stacks::clear() { stacks.clear(); }

std::vector<ControllerSynthesizer::Stack> ControllerSynthesizer::Stacks::get_all() const { return stacks; }

ControllerSynthesizer::ControllerSynthesizer(const EP *_ep, std::filesystem::path _out_file, const handoff_layout_t &_handoff_layout)
    : out_file(_out_file), handoff_layout(_handoff_layout),
      code_template(std::filesystem::path(__FILE__).parent_path() / "Templates" / TEMPLATE_FILENAME,
                    {
                        {MARKER_STATE_FIELDS, 1},
                        {MARKER_STATE_MEMBER_INIT_LIST, 3},
                        {MARKER_NF_INIT, 1},
                        {MARKER_NF_EXIT, 1},
                        {MARKER_NF_ARGS, 1},
                        {MARKER_NF_USER_SIGNAL_HANDLER, 1},
                        {MARKER_NF_PROCESS, 1},
                        {MARKER_NF_PROCESS_PROLOGUE, 1},
                        {MARKER_CPU_HDR_EXTRA, 1},
                    }),
      target_ep(_ep), transpiler(this) {}

coder_t &ControllerSynthesizer::get_current_coder() { return in_nf_init ? get(MARKER_NF_INIT) : get(MARKER_NF_PROCESS); }

coder_t &ControllerSynthesizer::get(const std::string &marker) { return code_template.get(marker); }

void ControllerSynthesizer::align_cpu_hdr_extra_field(coder_t &cpu_extra) {
  assert_or_panic(cpu_field_index < handoff_layout.cpu_field_padding.size(), "The cpu header has fields the data plane did not declare");
  const bits_t pad = handoff_layout.cpu_field_padding[cpu_field_index];
  if (pad > 0) {
    cpu_extra.indent();
    cpu_extra << "u8 align_" << cpu_field_index << "[" << pad / 8 << "];\n";
  }
  cpu_field_index++;
}

void ControllerSynthesizer::synthesize() {
  synthesize_nf_init();

  vars.clear();
  vars.push();

  const BDD *bdd = target_ep->get_bdd();

  symbol_t now     = bdd->get_time();
  symbol_t device  = bdd->get_device();
  symbol_t pkt_len = bdd->get_packet_len();

  // The nf_process parameter and the template's own locals, under their own names (a unique name
  // would be now_0, which nothing declares).
  alloc_var("now", now.expr, {}, EXACT_NAME);
  alloc_var("pkt_len", pkt_len.expr, {}, EXACT_NAME);

  // The packet's time is the switch's, shipped first after the cpu header (handoff_layout), not
  // the host's. The ingress keeps it as ingress_mac_tstamp[47:16], so the low 16 bits are gone: a
  // 65 us resolution, and 48 bits of nanoseconds wrap every three days, as the data plane's do.
  if (handoff_layout.ships_time) {
    coder_t &cpu_extra = get(MARKER_CPU_HDR_EXTRA);
    align_cpu_hdr_extra_field(cpu_extra);
    cpu_extra.indent();
    cpu_extra << "u32 time; // The switch's clock at the hand-off, ingress_mac_tstamp[47:16].\n";

    coder_t &prologue = get(MARKER_NF_PROCESS_PROLOGUE);
    prologue.indent();
    prologue << "now = ((time_ns_t)bswap32(cpu_hdr_extra->time)) << 16;\n";
  }
  if (handoff_layout.ships_time_low) {
    coder_t &cpu_extra = get(MARKER_CPU_HDR_EXTRA);
    align_cpu_hdr_extra_field(cpu_extra);
    cpu_extra.indent();
    cpu_extra << "u16 time_low; // ingress_mac_tstamp[15:0], the clock below that.\n";

    coder_t &prologue = get(MARKER_NF_PROCESS_PROLOGUE);
    prologue.indent();
    prologue << "now |= bswap16(cpu_hdr_extra->time_low);\n";
  }

  synthesize_cpu_token_bucket_sweep();
  synthesize_nf_process();
  assert_or_panic(cpu_field_index == handoff_layout.cpu_field_padding.size(), "The cpu header has fields the data plane did not declare");
  synthesize_state_member_init_list();

  // The data plane's state header, whole, after the cpu header on every packet to the controller.
  if (!handoff_layout.state_words.empty()) {
    coder_t &cpu_extra = get(MARKER_CPU_HDR_EXTRA);
    cpu_extra.indent();
    cpu_extra << "// The data plane's state header, as it follows the cpu header on every packet.\n";
    for (const auto &[word, width] : handoff_layout.state_words) {
      cpu_extra.indent();
      cpu_extra << (width == 8 ? "u8 " : width == 16 ? "u16 " : width == 32 ? "u32 " : width == 64 ? "u64 " : "u8 ") << "st_" << word;
      if (width != 8 && width != 16 && width != 32 && width != 64) {
        cpu_extra << "[" << width / 8 << "]";
      }
      cpu_extra << ";\n";
    }
  }

  std::ofstream ofs(out_file);
  ofs << code_template.dump();
  ofs.close();
}

// A token bucket the controller keeps is libnf's own, and nothing retires its entries: the data
// plane ignores tb_expire because a Tofino meter expires with the table entry it rides on, which
// is exactly what a controller-side bucket does not have. So the controller sweeps it itself,
// where the C does -- at the top of every packet it handles. Every packet reaches the controller
// when the bucket lives there, so this matches the C; were only some to reach it, buckets would
// merely outlive their window a little, the same approximation a table's idle timeout already
// makes. Skipped when the search placed Controller::TokenBucketExpire, which sweeps it inline.
void ControllerSynthesizer::synthesize_cpu_token_bucket_sweep() {
  const EPMeta &meta = target_ep->get_meta();
  if (meta.modules_counter.contains(ModuleType::Controller_TokenBucketExpire)) {
    return;
  }

  const BDD *bdd     = target_ep->get_bdd();
  const Context &ctx = target_ep->get_ctx();

  std::vector<addr_t> swept;
  bdd->get_root()->visit_nodes([&ctx, &swept](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const call_t &call = dynamic_cast<const Call *>(node)->get_call();
    if (call.function_name != "tb_expire") {
      return BDDNodeVisitAction::Continue;
    }

    const addr_t tb_addr = LibCore::expr_addr_to_obj_addr(call.args.at("tb").expr);
    if (ctx.check_ds_impl(tb_addr, DSImpl::Controller_TokenBucket)) {
      swept.push_back(tb_addr);
    }

    return BDDNodeVisitAction::Continue;
  });

  if (swept.empty()) {
    return;
  }

  const time_ns_t expiration_time = get_expiration_time(ctx);

  coder_t &prologue = get(MARKER_NF_PROCESS_PROLOGUE);
  for (const addr_t tb_addr : swept) {
    prologue.indent();
    prologue << "libnf::tb_expire(state->cpu_tb_" << std::to_string(tb_addr) << ", now, " << expiration_time << "LL);\n";
  }
}

void ControllerSynthesizer::synthesize_nf_init() {
  coder_t &nf_init = get(MARKER_NF_INIT);
  const BDD *bdd   = target_ep->get_bdd();

  const Context &ctx              = target_ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();
  const TNA &tna                  = tofino_ctx->get_tna();

  for (const tofino_recirculation_port_t &recirc_port : tna.tna_config.recirculation_ports) {
    nf_init.indent();
    nf_init << "state->ingress_port_to_nf_dev.add_recirc_entry(";
    nf_init << recirc_port.dev_port;
    nf_init << ");\n";
  }
  nf_init.indent();
  nf_init << "state->ingress_port_to_nf_dev.add_cpu_entry(asic_get_cpu_port());\n";
  nf_init << "\n";
  nf_init.indent();
  nf_init << "state->forwarding_tbl.add_fwd_to_cpu_entry();\n";
  for (const tofino_recirculation_port_t &recirc_port : tna.tna_config.recirculation_ports) {
    nf_init.indent();
    nf_init << "state->forwarding_tbl.add_recirc_entry(";
    nf_init << recirc_port.dev_port;
    nf_init << ");\n";
  }
  nf_init.indent();
  nf_init << "state->forwarding_tbl.add_drop_entry();\n";
  nf_init << "\n";
  for (const tofino_port_t &port : tna.tna_config.ports) {
    nf_init.indent();
    nf_init << "state->ingress_port_to_nf_dev.add_entry(";
    nf_init << "asic_get_dev_port(" << port.front_panel_port << "), ";
    nf_init << port.nf_device;
    nf_init << ");\n";

    nf_init.indent();
    nf_init << "state->forwarding_tbl.add_fwd_nf_dev_entry(";
    nf_init << port.nf_device << ", ";
    nf_init << "asic_get_dev_port(" << port.front_panel_port << ")";
    nf_init << ");\n";
  }

  ControllerTarget controller_target;
  for (const Call *call_node : bdd->get_init()) {
    std::vector<std::unique_ptr<Module>> candidate_modules;
    for (const std::unique_ptr<ModuleFactory> &factory : controller_target.module_factories) {
      std::unique_ptr<Module> module = factory->create(bdd, target_ep->get_ctx(), call_node);
      if (module) {
        candidate_modules.push_back(std::move(module));
      }
    }

    if (candidate_modules.empty()) {
      // A structure no node of the plan reads or writes was given no implementation, its own or
      // its coalesced map's: there is nothing to allocate.
      if (!call_node->get_obj().isNull()) {
        const addr_t obj                                     = LibCore::expr_addr_to_obj_addr(call_node->get_obj());
        const std::optional<map_coalescing_objs_t> coalesced = ctx.get_map_coalescing_objs(obj);
        if (!ctx.has_ds_impl(obj) && !(coalesced && ctx.has_ds_impl(coalesced->map))) {
          continue;
        }
      }
      ctx.debug();
      panic("No module found for call node %s", call_node->dump(true).c_str());
    } else if (candidate_modules.size() > 1) {
      std::stringstream err_msg;
      err_msg << "Multiple init module candidates for call node " << call_node->dump(true);
      err_msg << "\n";
      err_msg << "Candidates = [";
      for (size_t i = 0; i < candidate_modules.size(); i++) {
        err_msg << candidate_modules[i]->get_name();
        if (i + 1 < candidate_modules.size()) {
          err_msg << ", ";
        }
      }
      err_msg << "]";
      panic("%s", err_msg.str().c_str());
    }

    const Module *module = candidate_modules.front().get();

    nf_init.indent();
    nf_init << "// BDD node " << call_node->dump(true) << "\n";
    nf_init.indent();
    nf_init << "// Module " << module->get_name() << "\n";

    module->visit(*this, target_ep, nullptr);
  }
}

void ControllerSynthesizer::synthesize_nf_process() {
  change_to_process_coder();
  EPVisitor::visit(target_ep);
}

void ControllerSynthesizer::synthesize_state_member_init_list() {
  coder_t &coder = get(MARKER_STATE_MEMBER_INIT_LIST);

  for (const code_t &member : state_member_init_list) {
    coder << ",\n";
    coder.indent();
    coder << member;
  }
}

void ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node) {
  coder_t &coder = get(MARKER_NF_PROCESS);

  if (ep_node->get_module()->get_target() == TargetType::Controller) {
    coder.indent();
    coder << "// EP node  " << ep_node->get_id() << "\n";
    coder.indent();
    coder << "// BDD node " << ep_node->get_module()->get_node()->dump(true) << "\n";
  }

  EPVisitor::visit(ep, ep_node);
}

static bool is_numeric_buffer_value(klee::ref<klee::Expr> expr);

static bool vector_holds_numbers(const EP *ep, addr_t vector) {
  bool writes_number = false;
  bool writes_bytes  = false;
  ep->get_bdd()->get_root()->visit_nodes([&](const BDDNode *node) {
    if (node->get_type() == BDDNodeType::Call) {
      const Call *call_node = dynamic_cast<const Call *>(node);
      const call_t &call    = call_node->get_call();
      if (call.function_name == "vector_return" && call_node->is_vector_write() &&
          LibCore::expr_addr_to_obj_addr(call.args.at("vector").expr) == vector) {
        const klee::ref<klee::Expr> written = call.args.at("value").in;
        if (!is_constant(written)) {
          (is_numeric_buffer_value(written) ? writes_number : writes_bytes) = true;
        }
      }
    }
    return BDDNodeVisitAction::Continue;
  });
  return writes_number && !writes_bytes;
}

static bool is_from_packet(klee::ref<klee::Expr> expr) { return LibCore::expr_reads_symbol(expr, "packet_chunks"); }

// A paired entry's two fields are numbers on the switch. A field the NF computes (a time, a count)
// is that number; one it copies from the packet is the packet's bytes read as one, so its bytes
// in the NF's order are the number's reversed. Which one a field is shows in what the switch
// writes to it.
static std::array<bool, 2> paired_fields_are_numbers(const EP *ep, addr_t obj) {
  std::array<bool, 2> numbers = {true, true};
  ep->get_root()->visit_nodes([&](const EPNode *ep_node) {
    const Module *module = ep_node->get_module();
    if (module->get_type() != ModuleType::Tofino_VectorRegisterConditionalUpdate) {
      return EPNodeVisitAction::Continue;
    }
    const Tofino::VectorRegisterConditionalUpdate *update = dynamic_cast<const Tofino::VectorRegisterConditionalUpdate *>(module);
    if (update->get_obj() != obj || !update->get_pair()) {
      return EPNodeVisitAction::Continue;
    }
    for (unsigned field = 0; field < 2; field++) {
      numbers[field] = is_numeric_buffer_value(update->get_pair()->written[field]);
    }
    return EPNodeVisitAction::Stop;
  });
  return numbers;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToEgress *node) {
  const std::vector<EPNode *> &children = ep_node->get_children();
  assert(children.size() == 1 && "Expected single child");

  const bool enclosing = in_egress;
  in_egress            = true;
  visit(ep, children[0]);
  in_egress = enclosing;

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToController *node) {
  coder_t &coder     = get_current_coder();
  coder_t &cpu_extra = get(MARKER_CPU_HDR_EXTRA);

  const std::vector<EPNode *> &children = ep_node->get_children();
  assert(children.size() == 1 && "Expected single child");

  const EPNode *next_node      = children[0];
  const ep_node_id_t code_path = ep_node->get_id();
  code_paths.push_back(code_path);

  // The hand-off's symbols live in this code path alone: another hand-off names its own values
  // by the same cpu header fields (a state word holds a different value at each site), and its
  // code must not resolve them to the values of this one. A frame's push drops a name it already
  // holds, so the frame has to be this hand-off's own.
  vars.push();

  const Symbols &symbols = node->get_symbols();
  const auto site_it     = handoff_layout.symbol_word.find(ep_node->get_id());
  for (const symbol_t &symbol : symbols.get()) {
    if (vars.get(symbol.expr, TRANSPILER_OPT_NO_OPTION).has_value()) {
      continue;
    }

    const bits_t width = symbol.expr->getWidth();

    // A value the data plane keeps in its state header: read from the header's word, which
    // follows the cpu header on every packet (declared once, at the end of the struct).
    if (site_it != handoff_layout.symbol_word.end()) {
      if (const auto word_it = site_it->second.find(symbol.name); word_it != site_it->second.end()) {
        alloc_var("st_" + word_it->second, symbol.expr, {}, EXACT_NAME | IS_CPU_HDR_EXTRA | (width > 64 ? IS_PTR : NO_OPTION));
        continue;
      }
    }

    assert(width % 8 == 0 && "Unexpected width (not a multiple of 8)");
    assert(width >= 8 && "Unexpected width (less than 8)");

    // The data plane's field for the symbol at this hand-off (handoff_layout_t::cpu_symbol_field),
    // declared once, in its order, and named after the first symbol it carries, or after itself
    // if another field already has that name.
    code_t field = symbol.name;
    if (const auto fields_it = handoff_layout.cpu_symbol_field.find(ep_node->get_id()); fields_it != handoff_layout.cpu_symbol_field.end()) {
      if (const auto field_it = fields_it->second.find(symbol.name); field_it != fields_it->second.end()) {
        field = field_it->second;
      }
    }
    const auto [member_it, new_field] = cpu_hdr_extra_members.try_emplace(field, symbol.name);
    if (new_field && !cpu_hdr_extra_fields.insert(member_it->second).second) {
      member_it->second = field;
      cpu_hdr_extra_fields.insert(field);
    }
    const var_t var = alloc_var(member_it->second, symbol.expr, {}, EXACT_NAME | IS_CPU_HDR_EXTRA | (width > 64 ? IS_PTR : NO_OPTION));

    if (!new_field) {
      continue; // An earlier hand-off ships it too: the data plane declares the field once, in that order.
    }

    align_cpu_hdr_extra_field(cpu_extra);
    cpu_extra.indent();
    switch (width) {
    case 8: {
      cpu_extra << "u8 ";
      cpu_extra << var.name;
    } break;
    case 16: {
      cpu_extra << "u16 ";
      cpu_extra << var.name;
    } break;
    case 32: {
      cpu_extra << "u32 ";
      cpu_extra << var.name;
    } break;
    case 64: {
      cpu_extra << "u64 ";
      cpu_extra << var.name;
    } break;
    default: {
      cpu_extra << "u8 ";
      cpu_extra << var.name;
      cpu_extra << "[";
      cpu_extra << symbol.expr->getWidth() / 8;
      cpu_extra << "]";
    }
    }
    cpu_extra << ";\n";
  }

  coder.indent();
  coder << ((code_paths.size() == 1) ? "if " : "else if ");
  coder << "(bswap16(cpu_hdr->code_path) == " << ep->get_cpu_code_path(ep_node) << ") {\n";

  coder.inc();
  visit(ep, next_node);
  coder.dec();
  vars.pop();

  coder.indent();
  coder << "}\n";

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Ignore *node) {
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ParseHeader *node) {
  coder_t &coder = get_current_coder();

  const addr_t chunk_addr      = node->get_chunk_addr();
  klee::ref<klee::Expr> chunk  = node->get_chunk();
  klee::ref<klee::Expr> length = node->get_length();

  var_t hdr = alloc_var("hdr", chunk, chunk_addr, IS_PTR | IS_HEADER);

  coder.indent();
  coder << "u8* " << hdr.name << " = ";
  coder << "packet_consume(";
  coder << "pkt";
  coder << ", " << transpiler.transpile(length);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DnsGetResponse *node) {
  coder_t &coder = get_current_coder();

  const addr_t msg_addr               = node->get_msg_addr();
  const klee::ref<klee::Expr> length  = node->get_length();
  const klee::ref<klee::Expr> name    = node->get_dns_name();
  const klee::ref<klee::Expr> address = node->get_address();
  const klee::ref<klee::Expr> found   = node->get_found();

  const std::optional<var_t> msg = vars.get_by_addr(msg_addr);
  assert(msg.has_value() && "DNS message header not found");

  // After a punt the address and whether there was one arrive with the packet: the data plane
  // parsed them past records it stepped over, which the packet no longer carries. The name is
  // before those and is parsed here again. The address is the packet's bytes, the NF's uint32_t
  // as it sits in memory, so the CPU header field is taken as it is, not as a number.
  const bool shipped = vars.get(found, TRANSPILER_OPT_NO_OPTION).has_value();

  const var_t name_var = alloc_var("dns_name", name, {}, IS_BUFFER);
  coder.indent();
  coder << "buffer_t " << name_var.name << "(" << name->getWidth() / 8 << ");\n";

  if (shipped) {
    // The shipped word is read as a big-endian number; swapping it back gives the field as it is.
    const std::optional<var_t> shipped_address = vars.get(address, TRANSPILER_OPT_NO_OPTION);
    assert(shipped_address.has_value() && "The address was not shipped with the found flag");
    const var_t address_var   = alloc_var("dns_address", address, {}, NO_OPTION);
    const code_t parsed_after = create_unique_name("dns_address_parsed");
    coder.indent();
    coder << "u32 " << address_var.name << " = bswap32(" << shipped_address->name << ");\n";
    coder.indent();
    coder << "u32 " << parsed_after << ";\n";
    coder.indent();
    coder << "libnf::dns_get_response((const libnf::dns_hdr *)" << msg->name << ", " << transpiler.transpile(length) << ", (libnf::dns_name *)"
          << name_var.name << ".data, &" << parsed_after << ");\n";
    return EPVisitor::Action::doChildren;
  }

  const var_t address_var = alloc_var("dns_address", address, {}, NO_OPTION);
  const var_t found_var   = alloc_var("dns_response_found", found, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << address_var.name << ";\n";
  coder.indent();
  coder << "int " << found_var.name << " = libnf::dns_get_response(";
  coder << "(const libnf::dns_hdr *)" << msg->name;
  coder << ", " << transpiler.transpile(length);
  coder << ", (libnf::dns_name *)" << name_var.name << ".data";
  coder << ", &" << address_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ModifyHeader *node) {
  coder_t &coder = get_current_coder();

  const addr_t chunk_addr                    = node->get_chunk_addr();
  const std::vector<expr_mod_t> &changes     = node->get_changes();
  const std::vector<expr_byte_swap_t> &swaps = node->get_swaps();

  const std::optional<var_t> hdr = vars.get_by_addr(chunk_addr);
  assert(hdr.has_value() && "Header not found");

  std::unordered_set<bytes_t> bytes_already_dealt_with;
  for (const expr_byte_swap_t &byte_swap : swaps) {
    bytes_already_dealt_with.insert(byte_swap.byte0);
    bytes_already_dealt_with.insert(byte_swap.byte1);
  }

  // Every new byte is an expression over the chunk as borrowed, so all of them are computed
  // before any of them is stored: written one by one, a SYN-ACK took its ack from the
  // seq bytes just overwritten (ack = new seq + 1 instead of the client's seq + 1).
  std::vector<std::pair<bytes_t, code_t>> new_bytes; // Chunk byte -> the temporary holding it.
  for (const expr_mod_t &mod : changes) {
    symbolic_reads_t symbolic_reads = get_unique_symbolic_reads(mod.expr, "checksum");
    if (!symbolic_reads.empty()) {
      continue;
    }

    if (bytes_already_dealt_with.find(mod.offset / 8) != bytes_already_dealt_with.end()) {
      continue;
    }

    const bytes_t size = mod.width / 8;
    for (bytes_t i = 0; i < size; i++) {
      const bytes_t byte  = mod.offset / 8 + i;
      const code_t holder = hdr.value().name + "_" + std::to_string(ep_node->get_id()) + "_b" + std::to_string(byte);
      coder.indent();
      coder << "const u8 " << holder << " = ";
      if (size == 1) {
        coder << transpiler.transpile(mod.expr);
      } else {
        coder << transpiler.transpile(solver_toolbox.exprBuilder->Extract(mod.expr, i * 8, 8));
      }
      coder << ";\n";
      new_bytes.emplace_back(byte, holder);
    }
  }

  for (const expr_byte_swap_t &byte_swap : swaps) {
    coder.indent();
    coder << "std::swap(";
    coder << hdr.value().name << "[" << byte_swap.byte0 << "]";
    coder << ", ";
    coder << hdr.value().name << "[" << byte_swap.byte1 << "]";
    coder << ");\n";
  }

  for (const auto &[byte, holder] : new_bytes) {
    coder.indent();
    coder << hdr.value().name << "[" << byte << "] = " << holder << ";\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ChecksumUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t ip_hdr_addr = node->get_ip_hdr_addr();
  const addr_t l4_hdr_addr = node->get_l4_hdr_addr();
  const symbol_t checksum  = node->get_checksum();

  std::optional<var_t> ip_hdr = vars.get_by_addr(ip_hdr_addr);
  std::optional<var_t> l4_hdr = vars.get_by_addr(l4_hdr_addr);

  assert(ip_hdr.has_value() && "IP header not found");
  assert(l4_hdr.has_value() && "L4 header not found");

  coder.indent();
  coder << "trigger_update_ipv4_tcpudp_checksums = true;\n";
  coder.indent();
  coder << "l3_hdr = (void *)" << ip_hdr.value().name << ";\n";
  coder.indent();
  coder << "l4_hdr = (void *)" << l4_hdr.value().name << ";\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::If *node) {
  coder_t &ingress = get_current_coder();

  const klee::ref<klee::Expr> condition = node->get_condition();
  const std::vector<EPNode *> &children = ep_node->get_children();
  assert(children.size() == 2 && "If node must have 2 children");

  const EPNode *then_node = children[0];
  const EPNode *else_node = children[1];

  ingress.indent();
  ingress << "if (";
  ingress << transpiler.transpile(condition);
  ingress << ") {\n";

  ingress.inc();
  vars.push();
  visit(ep, then_node);
  vars.pop();
  ingress.dec();

  ingress.indent();
  ingress.stream << "} else {\n";

  ingress.inc();
  vars.push();
  visit(ep, else_node);
  vars.pop();
  ingress.dec();

  ingress.indent();
  ingress << "}\n";

  return EPVisitor::Action::skipChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Then *node) {
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Else *node) {
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Forward *node) {
  coder_t &coder = get_current_coder();

  klee::ref<klee::Expr> dst_device = node->get_dst_device();

  coder.indent();
  coder << "cpu_hdr->egress_dev = bswap16(";
  coder << transpiler.transpile(dst_device);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Broadcast *node) {
  panic("TODO: Controller::Broadcast");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Drop *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  coder << "result.forward = false;\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::AbortTransaction *node) {
  coder_t &coder = get_current_coder();
  abort_transaction(coder);
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableAllocate *node) {
  const addr_t obj                  = node->get_obj();
  const Tofino::MapTable *map_table = get_unique_tofino_ds_from_obj<Tofino::MapTable>(ep, obj);

  transpile_map_table_decl(map_table);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableLookup *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                    = node->get_obj();
  const klee::ref<klee::Expr> key     = node->get_key();
  const klee::ref<klee::Expr> value   = node->get_value();
  const std::optional<symbol_t> found = node->get_found();

  const Tofino::MapTable *map_table = get_unique_tofino_ds_from_obj<Tofino::MapTable>(ep, obj);

  const var_t key_var   = transpile_buffer_decl_and_set(coder, map_table->id + "_key", key, true);
  const var_t value_var = alloc_var("value", value, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  if (found.has_value()) {
    const var_t found_var = alloc_var("found", found->expr, {}, NO_OPTION);
    coder << "bool " << found_var.name << " = ";
  }
  coder << "state->" << map_table->id << ".get(";
  coder << key_var.name;
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();

  const Tofino::MapTable *map_table = get_unique_tofino_ds_from_obj<Tofino::MapTable>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, map_table->id + "_key", key, true);

  coder.indent();
  coder << "state->" << map_table->id << ".put(";
  coder << key_var.name;
  coder << ", " << transpiler.transpile(value);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableDelete *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::MapTableDelete");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableAllocate *node) {
  const addr_t obj                         = node->get_obj();
  const Tofino::MapSetTable *map_set_table = get_unique_tofino_ds_from_obj<Tofino::MapSetTable>(ep, obj);

  transpile_map_set_table_decl(map_set_table);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableLookup *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                    = node->get_obj();
  const klee::ref<klee::Expr> key     = node->get_key();
  const std::optional<symbol_t> found = node->get_found();

  const Tofino::MapSetTable *map_set_table = get_unique_tofino_ds_from_obj<Tofino::MapSetTable>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, map_set_table->id + "_key", key, true);

  coder.indent();
  if (found.has_value()) {
    const var_t found_var = alloc_var("found", found->expr, {}, NO_OPTION);
    coder << "bool " << found_var.name << " = ";
  }
  coder << "state->" << map_set_table->id << ".get(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                = node->get_obj();
  const klee::ref<klee::Expr> key = node->get_key();

  const Tofino::MapTable *map_table = get_unique_tofino_ds_from_obj<Tofino::MapTable>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, map_table->id + "_key", key, true);

  coder.indent();
  coder << "state->" << map_table->id << ".put(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableInsert *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                = node->get_obj();
  const klee::ref<klee::Expr> key = node->get_key();
  const symbol_t success          = node->get_index_allocation_success();

  const Tofino::MapSetTable *map_set_table = get_unique_tofino_ds_from_obj<Tofino::MapSetTable>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, map_set_table->id + "_key", key, true);

  const var_t success_var = alloc_var("success", success.expr, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << success_var.name << " = ";
  coder << "state->" << map_set_table->id << ".put(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableDelete *node) {
  panic("TODO: Controller::DataplaneMapSetTableDelete");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableAllocate *node) {
  const addr_t obj                                 = node->get_obj();
  const Tofino::GuardedMapTable *guarded_map_table = get_unique_tofino_ds_from_obj<Tofino::GuardedMapTable>(ep, obj);

  transpile_guarded_map_table_decl(guarded_map_table);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableLookup *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                    = node->get_obj();
  const klee::ref<klee::Expr> key     = node->get_key();
  const klee::ref<klee::Expr> value   = node->get_value();
  const std::optional<symbol_t> found = node->get_found();

  const Tofino::GuardedMapTable *guarded_map_table = get_unique_tofino_ds_from_obj<Tofino::GuardedMapTable>(ep, obj);

  const var_t key_var   = transpile_buffer_decl_and_set(coder, guarded_map_table->id + "_key", key, true);
  const var_t value_var = alloc_var("value", value, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  if (found.has_value()) {
    const var_t found_var = alloc_var("found", found->expr, {}, NO_OPTION);
    coder << "bool " << found_var.name << " = ";
  }
  coder << "state->" << guarded_map_table->id << ".get(";
  coder << key_var.name;
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableGuardCheck *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                            = node->get_obj();
  const symbol_t &guard_allow_symbol          = node->get_guard_allow();
  klee::ref<klee::Expr> guard_allow_condition = node->get_guard_allow_condition();

  const Tofino::GuardedMapTable *guarded_map_table = get_unique_tofino_ds_from_obj<Tofino::GuardedMapTable>(ep, obj);

  const var_t guard_allow_var = alloc_var("guard_allow", guard_allow_symbol.expr, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << guard_allow_var.name << " = ";
  coder << "state->" << guarded_map_table->id << ".guard_check();\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();

  const Tofino::GuardedMapTable *guarded_map_table = get_unique_tofino_ds_from_obj<Tofino::GuardedMapTable>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, guarded_map_table->id + "_key", key, true);

  coder.indent();
  coder << "state->" << guarded_map_table->id << ".put(";
  coder << key_var.name;
  coder << ", " << transpiler.transpile(value);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableDelete *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::GuardedMapTableDelete");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableAllocate *node) {
  const addr_t obj                        = node->get_obj();
  const Tofino::VectorTable *vector_table = get_unique_tofino_ds_from_obj<Tofino::VectorTable>(ep, obj);

  transpile_vector_table_decl(ep, vector_table);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableLookup *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> index = node->get_index();
  const klee::ref<klee::Expr> value = node->get_value();

  const Tofino::VectorTable *vector_table = get_unique_tofino_ds_from_obj<Tofino::VectorTable>(ep, obj);

  var_t value_var = alloc_var("value", value, {}, IS_BUFFER);

  coder.indent();
  coder << "buffer_t " << value_var.name << ";\n";

  coder.indent();
  coder << "state->" << vector_table->id << ".read(";
  coder << transpiler.transpile(index);
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();

  const Tofino::VectorTable *vector_table = get_unique_tofino_ds_from_obj<Tofino::VectorTable>(ep, obj);

  const var_t value_var = transpile_buffer_decl_and_set(coder, vector_table->id + "_value", value, true);

  coder.indent();
  coder << "state->" << vector_table->id << ".write(";
  coder << transpiler.transpile(key);
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableAllocate *node) {
  const addr_t obj                = node->get_obj();
  const time_ns_t expiration_time = get_expiration_time(ep->get_ctx());

  const Tofino::DchainTable *dchain_table = get_unique_tofino_ds_from_obj<Tofino::DchainTable>(ep, obj);

  transpile_dchain_table_decl(dchain_table, expiration_time);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableIsIndexAllocated *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj            = node->get_obj();
  klee::ref<klee::Expr> index = node->get_index();
  const symbol_t is_allocated = node->get_is_allocated();

  const Tofino::DchainTable *dchain_table = get_unique_tofino_ds_from_obj<Tofino::DchainTable>(ep, obj);

  var_t is_allocated_var = alloc_var("is_allocated", is_allocated.expr, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << is_allocated_var.name << " = ";
  coder << "state->" << dchain_table->id;
  coder << ".is_index_allocated(";
  coder << transpiler.transpile(index);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableRefreshIndex *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj            = node->get_obj();
  klee::ref<klee::Expr> index = node->get_index();

  const Tofino::DchainTable *dchain_table = get_unique_tofino_ds_from_obj<Tofino::DchainTable>(ep, obj);

  coder.indent();
  coder << "state->" << dchain_table->id;
  coder << ".refresh_index(";
  coder << transpiler.transpile(index);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableAllocateNewIndex *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                      = node->get_obj();
  klee::ref<klee::Expr> allocated_index = node->get_allocated_index();
  klee::ref<klee::Expr> success         = node->get_success();

  const Tofino::DchainTable *dchain_table = get_unique_tofino_ds_from_obj<Tofino::DchainTable>(ep, obj);

  var_t allocated_index_var = alloc_var("allocated_index", allocated_index, {}, NO_OPTION);
  var_t success_var         = alloc_var("success", success, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << allocated_index_var.name << ";\n";

  coder.indent();
  coder << "bool " << success_var.name << " = ";
  coder << "state->" << dchain_table->id;
  coder << ".allocate_new_index(";
  coder << allocated_index_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableFreeIndex *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::DchainTableFreeIndex");
  return EPVisitor::Action::doChildren;
}

// A Controller_DoubleChain is a libnf CPU index allocator (embedded in libsycon), held
// in the controller state. The index range is not on the module, so read it from the
// dchain_allocate BDD call.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DchainAllocate *node) {
  const code_t name = "cpu_dchain_" + std::to_string(node->get_dchain_addr());

  const Call *call_node             = dynamic_cast<const Call *>(node->get_node());
  const call_t &call                = call_node->get_call();
  const klee::ref<klee::Expr> range = call.args.at("index_range").expr;

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::DoubleChain *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::dchain_allocate(" << transpiler.transpile(range) << ", &state->" << name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DchainAllocateNewIndex *node) {
  coder_t &coder = get_current_coder();

  const code_t name     = "cpu_dchain_" + std::to_string(node->get_dchain_addr());
  const var_t index_var = alloc_var("dchain_index", node->get_index_out(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << index_var.name << ";\n";
  coder.indent();
  if (node->get_not_out_of_space().has_value()) {
    const var_t ok_var = alloc_var("dchain_allocated", node->get_not_out_of_space()->expr, {}, NO_OPTION);
    coder << "int " << ok_var.name << " = ";
  }
  coder << "libnf::dchain_allocate_new_index(state->" << name << ", &" << index_var.name << ", " << transpiler.transpile(node->get_time()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DchainRejuvenateIndex *node) {
  coder_t &coder = get_current_coder();

  const code_t name = "cpu_dchain_" + std::to_string(node->get_dchain_addr());

  coder.indent();
  coder << "libnf::dchain_rejuvenate_index(state->" << name << ", " << transpiler.transpile(node->get_index()) << ", "
        << transpiler.transpile(node->get_time()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DchainIsIndexAllocated *node) {
  coder_t &coder = get_current_coder();

  const code_t name            = "cpu_dchain_" + std::to_string(node->get_dchain_addr());
  const var_t is_allocated_var = alloc_var("is_allocated", node->get_is_allocated().expr, {}, NO_OPTION);

  coder.indent();
  coder << "int " << is_allocated_var.name << " = libnf::dchain_is_index_allocated(state->" << name << ", " << transpiler.transpile(node->get_index())
        << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DchainFreeIndex *node) {
  coder_t &coder = get_current_coder();

  const code_t name = "cpu_dchain_" + std::to_string(node->get_dchain_addr());

  coder.indent();
  coder << "libnf::dchain_free_index(state->" << name << ", " << transpiler.transpile(node->get_index()) << ");\n";

  return EPVisitor::Action::doChildren;
}

// A Controller_Vector is a libnf CPU vector (embedded in libsycon), held in the
// controller state. Allocate: add a `libnf::Vector *` state field + libnf::vector_allocate
// in nf_init. Read: borrow the cell (a raw byte pointer) keyed by its addr so the write
// can find it, plus a scalar copy so value reads resolve. Write: apply the byte-level
// modifications through that pointer, then libnf::vector_return.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::VectorAllocate *node) {
  const addr_t obj  = node->get_obj();
  const code_t name = "cpu_vector_" + std::to_string(obj);

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::Vector *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::vector_allocate(" << transpiler.transpile(node->get_elem_size()) << ", " << transpiler.transpile(node->get_capacity())
          << ", &state->" << name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::VectorRead *node) {
  coder_t &coder = get_current_coder();

  const code_t vecname              = "cpu_vector_" + std::to_string(node->get_vector_addr());
  const klee::ref<klee::Expr> index = node->get_index();
  const klee::ref<klee::Expr> value = node->get_value();
  const addr_t value_addr           = node->get_value_addr();
  const bits_t width                = value->getWidth();

  // The borrowed cell as a raw byte pointer, keyed by its address so VectorWrite can
  // reach it. Bit-slice reads of the value resolve through this (is_ptr get_slice derefs).
  const var_t cell = alloc_var("vector_cell", value, value_addr, IS_PTR);
  coder.indent();
  coder << "u8 *" << cell.name << ";\n";
  coder.indent();
  coder << "libnf::vector_borrow(state->" << vecname << ", " << transpiler.transpile(index) << ", (void **)&" << cell.name << ");\n";

  // A scalar copy so full-value reads (arithmetic on the cell) resolve to a scalar
  // rather than the pointer. Inserted after `cell`, so exact matches prefer it.
  if (width == 8 || width == 16 || width == 32 || width == 64) {
    const code_t type    = Transpiler::type_from_size(width);
    const var_t val_copy = alloc_var("vector_value", value, {}, NO_OPTION);
    coder.indent();
    coder << type << " " << val_copy.name << " = *(" << type << " *)" << cell.name << ";\n";
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::VectorWrite *node) {
  coder_t &coder = get_current_coder();

  const code_t vecname                   = "cpu_vector_" + std::to_string(node->get_vector_addr());
  const klee::ref<klee::Expr> index      = node->get_index();
  const addr_t value_addr                = node->get_value_addr();
  const std::vector<expr_mod_t> &changes = node->get_modifications();

  // Normally a preceding VectorRead borrowed the cell and registered its pointer by addr. But a
  // write-only borrow (a fresh cell borrowed only to initialize it, never read) maps to Ignore, so
  // no VectorRead ran. In that case borrow the cell here ourselves.
  const std::optional<var_t> cell = vars.get_by_addr(value_addr);
  code_t cell_name;
  if (cell.has_value()) {
    cell_name = cell->name;
  } else {
    // Bound like VectorRead binds them: the new bytes are expressions over the borrowed value.
    const Call *vector_return = dynamic_cast<const Call *>(node->get_node());
    assert(vector_return && "Vector write node is not a call");
    const klee::ref<klee::Expr> value = vector_return->get_vector_borrow_from_return()->get_call().extra_vars.at("borrowed_cell").second;
    const bits_t width                = value->getWidth();

    const var_t cell_var = alloc_var("vector_cell", value, value_addr, IS_PTR);
    cell_name            = cell_var.name;
    coder.indent();
    coder << "u8 *" << cell_name << ";\n";
    coder.indent();
    coder << "libnf::vector_borrow(state->" << vecname << ", " << transpiler.transpile(index) << ", (void **)&" << cell_name << ");\n";

    if (width == 8 || width == 16 || width == 32 || width == 64) {
      const code_t type    = Transpiler::type_from_size(width);
      const var_t val_copy = alloc_var("vector_value", value, {}, NO_OPTION);
      coder.indent();
      coder << type << " " << val_copy.name << " = *(" << type << " *)" << cell_name << ";\n";
    }
  }

  // Apply the modified bytes through the borrowed pointer (like ModifyHeader), then
  // return the cell to the vector.
  for (const expr_mod_t &mod : changes) {
    const bytes_t size = mod.width / 8;
    for (bytes_t i = 0; i < size; i++) {
      coder.indent();
      coder << cell_name << "[" << ((mod.offset / 8) + i) << "] = ";
      if (size == 1) {
        coder << transpiler.transpile(mod.expr);
      } else {
        coder << transpiler.transpile(solver_toolbox.exprBuilder->Extract(mod.expr, i * 8, 8));
      }
      coder << ";\n";
    }
  }

  coder.indent();
  coder << "libnf::vector_return(state->" << vecname << ", " << transpiler.transpile(index) << ", " << cell_name << ");\n";

  return EPVisitor::Action::doChildren;
}

// A Controller_Map is a libnf CPU map (embedded in libsycon), held in the controller
// state. The key is materialized into a buffer_t (like the Dataplane map modules) and
// passed to libnf by its raw `.data` pointer.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTableAllocate *node) {
  transpile_cache_table_decl(get_unique_tofino_ds_from_obj<Tofino::CacheTable>(ep, node->get_obj()));
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTableLookup *node) {
  coder_t &coder = get_current_coder();

  const Tofino::CacheTable *cache_table = get_unique_tofino_ds_from_obj<Tofino::CacheTable>(ep, node->get_obj());

  const var_t key_var   = transpile_buffer_decl_and_set(coder, cache_table->id + "_key", node->get_key(), true);
  const var_t value_var = alloc_var("value", node->get_value(), {}, NO_OPTION);
  const var_t found_var = alloc_var("found", node->get_found().expr, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  coder << "bool " << found_var.name << " = state->" << cache_table->id << ".get(" << key_var.name << ", " << value_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTablePut *node) {
  coder_t &coder = get_current_coder();

  const Tofino::CacheTable *cache_table = get_unique_tofino_ds_from_obj<Tofino::CacheTable>(ep, node->get_obj());

  const var_t key_var = transpile_buffer_decl_and_set(coder, cache_table->id + "_key", node->get_key(), true);

  coder.indent();
  coder << "state->" << cache_table->id << ".put(" << key_var.name << ", " << transpiler.transpile(node->get_value()) << ");\n";

  return EPVisitor::Action::doChildren;
}

// The cache kept by the controller itself: libnf's, the very structure the NF's C code runs.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CacheAllocate *node) {
  const code_t name = "cpu_cache_" + std::to_string(node->get_obj());

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::Cache *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::cache_allocate(" << transpiler.transpile(node->get_capacity()) << ", " << transpiler.transpile(node->get_key_size())
          << ", &state->" << name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CacheGet *node) {
  coder_t &coder = get_current_coder();

  const code_t name     = "cpu_cache_" + std::to_string(node->get_obj());
  const var_t key_var   = transpile_buffer_decl_and_set(coder, "cache_key", node->get_key(), true);
  const var_t value_var = alloc_var("cache_value", node->get_value(), {}, NO_OPTION);
  const var_t found_var = alloc_var("cache_has_key", node->get_found().expr, {}, NO_OPTION);

  coder.indent();
  coder << "int " << value_var.name << ";\n";
  coder.indent();
  coder << "int " << found_var.name << " = libnf::cache_get(state->" << name << ", " << key_var.name << ".data, &" << value_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CachePut *node) {
  coder_t &coder = get_current_coder();

  const code_t name   = "cpu_cache_" + std::to_string(node->get_obj());
  const var_t key_var = transpile_buffer_decl_and_set(coder, "cache_key", node->get_key(), true);

  coder.indent();
  coder << "libnf::cache_put(state->" << name << ", " << key_var.name << ".data, " << transpiler.transpile(node->get_value()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreeAllocate *node) {
  transpile_decision_tree_tables_decl(get_unique_tofino_ds_from_obj<Tofino::DecisionTreeTables>(ep, node->get_obj()));
  return EPVisitor::Action::doChildren;
}

// The file is read when the controller starts, as the NF reads it when it starts.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreeFromFile *node) {
  const Tofino::DecisionTreeTables *tables = get_unique_tofino_ds_from_obj<Tofino::DecisionTreeTables>(ep, node->get_obj());

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "state->" << tables->id << ".from_file(" << tables->tree_index(node->get_obj()) << ", \"" << LibCore::expr_to_ascii(node->get_fname())
          << "\");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreePredict *node) {
  coder_t &coder = get_current_coder();

  const Tofino::DecisionTreeTables *tables = get_unique_tofino_ds_from_obj<Tofino::DecisionTreeTables>(ep, node->get_obj());

  const var_t features_var   = transpile_buffer_decl_and_set(coder, tables->id + "_features", node->get_features(), true, /*memory_image=*/true);
  const var_t prediction_var = alloc_var("prediction", node->get_prediction(), {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << prediction_var.name << " = state->" << tables->id << ".predict(" << tables->tree_index(node->get_obj()) << ", "
        << features_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

// The tree kept by the controller itself: libnf's, the very structure the NF's C code runs.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreeAllocate *node) {
  const code_t name                 = "cpu_tree_" + std::to_string(node->get_obj());
  const decision_tree_config_t &cfg = ep->get_ctx().get_decision_tree_config(node->get_obj());

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::DecisionTree *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "{\n";
  nf_init.inc();
  nf_init.indent();
  nf_init << "const u32 max_bins[] = {";
  for (size_t i = 0; i < cfg.max_bins.size(); i++) {
    nf_init << (i == 0 ? "" : ", ") << cfg.max_bins[i];
  }
  nf_init << "};\n";
  nf_init.indent();
  nf_init << "libnf::decision_tree_allocate(" << cfg.capacity << ", " << cfg.max_bins.size() << ", max_bins, &state->" << name << ");\n";
  nf_init.dec();
  nf_init.indent();
  nf_init << "}\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreeFromFile *node) {
  const code_t name = "cpu_tree_" + std::to_string(node->get_obj());

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::decision_tree_from_file(state->" << name << ", sycon::nf_file(\"" << LibCore::expr_to_ascii(node->get_fname())
          << "\").c_str());\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreePredict *node) {
  coder_t &coder = get_current_coder();

  const code_t name          = "cpu_tree_" + std::to_string(node->get_obj());
  const var_t features_var   = transpile_buffer_decl_and_set(coder, "tree_features", node->get_features(), true, /*memory_image=*/true);
  const var_t prediction_var = alloc_var("prediction", node->get_prediction(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << prediction_var.name << " = libnf::decision_tree_predict(state->" << name << ", (const u32 *)" << features_var.name
        << ".data);\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::MapAllocate *node) {
  const code_t name = "cpu_map_" + std::to_string(node->get_map_addr());

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::Map *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::map_allocate(" << transpiler.transpile(node->get_capacity()) << ", " << transpiler.transpile(node->get_key_size())
          << ", &state->" << name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::MapGet *node) {
  coder_t &coder = get_current_coder();

  const code_t name       = "cpu_map_" + std::to_string(node->get_map_addr());
  const var_t key_var     = transpile_buffer_decl_and_set(coder, "map_key", node->get_key(), true);
  const var_t value_var   = alloc_var("map_value", node->get_value_out(), {}, NO_OPTION);
  const var_t success_var = alloc_var("map_has_key", node->get_success(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << value_var.name << ";\n";
  coder.indent();
  coder << "int " << success_var.name << " = libnf::map_get(state->" << name << ", " << key_var.name << ".data, &" << value_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::MapPut *node) {
  coder_t &coder = get_current_coder();

  const code_t name   = "cpu_map_" + std::to_string(node->get_map_addr());
  const var_t key_var = transpile_buffer_decl_and_set(coder, "map_key", node->get_key(), true);

  coder.indent();
  coder << "libnf::map_put(state->" << name << ", " << key_var.name << ".data, " << transpiler.transpile(node->get_value()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::MapErase *node) {
  coder_t &coder = get_current_coder();

  const code_t name     = "cpu_map_" + std::to_string(node->get_map_addr());
  const var_t key_var   = transpile_buffer_decl_and_set(coder, "map_key", node->get_key(), true);
  const var_t trash_var = alloc_var("map_trash", node->get_trash(), {}, NO_OPTION);

  coder.indent();
  coder << "void *" << trash_var.name << ";\n";
  coder.indent();
  coder << "libnf::map_erase(state->" << name << ", " << key_var.name << ".data, &" << trash_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ChtAllocate *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::ChtAllocate");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ChtFindBackend *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::ChtFindBackend");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::HashObj *node) {
  coder_t &coder = get_current_coder();

  const klee::ref<klee::Expr> in   = node->get_in();
  const klee::ref<klee::Expr> hash = node->get_hash();
  const bytes_t size               = in->getWidth() / 8;

  const var_t obj_var  = transpile_buffer_decl_and_set(coder, "hashed_obj", in, true, /*memory_image=*/true);
  const var_t hash_var = alloc_var("hash", hash, {}, NO_OPTION);

  const std::vector<LibBDD::symmetric_pair_t> &pairs = node->get_symmetric_pairs();
  if (pairs.empty()) {
    coder.indent();
    coder << Transpiler::type_from_expr(hash) << " " << hash_var.name << " = libnf::hash_obj(" << obj_var.name << ".data, " << size << ");\n";
    return EPVisitor::Action::doChildren;
  }

  const code_t pairs_name = hash_var.name + "_pairs";
  coder.indent();
  coder << "static const libnf::symmetric_pair " << pairs_name << "[] = {";
  for (const LibBDD::symmetric_pair_t &pair : pairs) {
    coder << "{" << pair.offset_a << ", " << pair.offset_b << ", " << pair.size << "},";
  }
  coder << "};\n";
  coder.indent();
  coder << Transpiler::type_from_expr(hash) << " " << hash_var.name << " = libnf::hash_obj_symmetric(" << obj_var.name << ".data, " << size << ", "
        << pairs_name << ", " << pairs.size() << ");\n";
  return EPVisitor::Action::doChildren;
}

// The math ops below are stateless: evaluate libnf's implementation (embedded in
// libsycon, namespaced under libnf::) on the transpiled inputs and bind the result so
// downstream nodes resolve to it. Semantics match the NF/switch exactly (same libnf).

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::FindFirstSetBit *node) {
  coder_t &coder                  = get_current_coder();
  const code_t x_code             = transpiler.transpile(node->get_x());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("first_set_bit", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::find_first_set_bit(" << x_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CountTrailingZeros *node) {
  coder_t &coder                  = get_current_coder();
  const code_t x_code             = transpiler.transpile(node->get_x());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("trailing_zeros", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::count_trailing_zeros(" << x_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Max *node) {
  coder_t &coder                  = get_current_coder();
  const code_t a_code             = transpiler.transpile(node->get_a());
  const code_t b_code             = transpiler.transpile(node->get_b());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("maximum", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::max(" << a_code << ", " << b_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ApproximateSquare *node) {
  coder_t &coder                  = get_current_coder();
  const code_t x_code             = transpiler.transpile(node->get_x());
  const code_t bits_code          = transpiler.transpile(node->get_significant_bits());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("squared", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::approximate_square(" << x_code << ", " << bits_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Min *node) {
  coder_t &coder                  = get_current_coder();
  const code_t a_code             = transpiler.transpile(node->get_a());
  const code_t b_code             = transpiler.transpile(node->get_b());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("minimum", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::min(" << a_code << ", " << b_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::PowerOfTwo *node) {
  coder_t &coder                  = get_current_coder();
  const code_t exp_code           = transpiler.transpile(node->get_exponent());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("power", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::power_of_two(" << exp_code << ");\n";
  return EPVisitor::Action::doChildren;
}

namespace {

// The C type holding a value of `width` bits, and the mask that keeps it in `width` bits
// when the type is wider (the NF's arithmetic wraps at `width`, e.g. a 48-bit result).
std::pair<code_t, code_t> value_type_and_mask(bits_t width) {
  assert(width >= 1 && width <= 64 && "Unsupported value width");
  const bits_t native = width <= 8 ? 8 : width <= 16 ? 16 : width <= 32 ? 32 : 64;
  const code_t type   = width == 1 ? "bool" : "u" + std::to_string(native);
  if (width == 1 || width == native) {
    return {type, ""};
  }
  return {type, std::to_string((1ull << width) - 1) + "ull"};
}

} // namespace

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::ArithmeticOp *node) {
  coder_t &coder                  = get_current_coder();
  const code_t value_code         = transpiler.transpile(node->get_value());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("unrolled", out, {}, NO_OPTION);
  const auto [type, mask]         = value_type_and_mask(out->getWidth());
  coder.indent();
  coder << type << " " << out_var.name << " = " << (mask.empty() ? value_code : "(" + value_code + ") & " + mask) << ";\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::RotateLeft *node) {
  coder_t &coder                  = get_current_coder();
  const code_t x_code             = transpiler.transpile(node->get_x());
  const code_t n_code             = transpiler.transpile(node->get_n());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("rotated", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::rotate_left(" << x_code << ", " << n_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Divide *node) {
  coder_t &coder                  = get_current_coder();
  const code_t num_code           = transpiler.transpile(node->get_numerator());
  const code_t den_code           = transpiler.transpile(node->get_denominator());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("quotient", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::divide(" << num_code << ", " << den_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Ln *node) {
  coder_t &coder                  = get_current_coder();
  const code_t x_code             = transpiler.transpile(node->get_x());
  const code_t scale_code         = transpiler.transpile(node->get_scale());
  const klee::ref<klee::Expr> out = node->get_out();
  const var_t out_var             = alloc_var("logarithm", out, {}, NO_OPTION);
  coder.indent();
  coder << Transpiler::type_from_expr(out) << " " << out_var.name << " = libnf::ln(" << x_code << ", " << scale_code << ");\n";
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterAllocate *node) {
  addr_t obj = node->get_obj();

  const Tofino::VectorRegister *vector_register = get_unique_tofino_ds_from_obj<Tofino::VectorRegister>(ep, obj);
  transpile_vector_register_decl(vector_register, ep->get_ctx().get_vector_periodic_clear(obj));

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorIncOrSwap *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                     = node->get_obj();
  const klee::ref<klee::Expr> index    = node->get_index();
  const klee::ref<klee::Expr> pair_in  = node->get_pair_in();
  const klee::ref<klee::Expr> pair_out = node->get_pair_out();
  const bytes_t key_size               = node->get_key_size() / 8;
  const bytes_t pair_size              = pair_in->getWidth() / 8;
  const bytes_t count_size             = pair_size - key_size;

  const Tofino::VectorRegister *vector_register = get_unique_tofino_ds_from_obj<Tofino::VectorRegister>(ep, obj);

  // The pair as the NF holds it: the key's bytes, then the count little-endian. The cell as the
  // register holds it: the key's bytes too, then the count as a number (big-endian in the buffer,
  // like every register value). The two only differ in the count's byte order.
  const var_t pair_var = transpile_buffer_decl_and_set(coder, vector_register->id + "_pair", pair_in, true, true);

  // The packet is processed inside one transaction, and a read from the switch in it does not
  // see the transaction's own writes: a cell this packet already wrote is taken from the buffer
  // that wrote it, which stays in scope for the rest of the path.
  code_t cell_var;
  if (const std::optional<var_t> written = vars.get(dataplane_cell_key(obj, index), TRANSPILER_OPT_NO_OPTION)) {
    cell_var = written->name;
  } else {
    cell_var = create_unique_name(vector_register->id + "_cell");
    coder.indent();
    coder << "buffer_t " << cell_var << "(" << pair_size << ");\n";
    coder.indent();
    // The copy of the pipe the packet came through: the data plane's latest (VectorRegister::get).
    coder << "state->" << vector_register->id << ".get(" << transpiler.transpile(index) << ", " << cell_var
          << ", Register::pipe_of(bswap16(cpu_hdr->ingress_port)));\n";
    bind_buffer(cell_var, dataplane_cell_key(obj, index));
  }

  const code_t cell_key    = cell_var + ".get(0, " + std::to_string(key_size) + ")";
  const code_t pair_key    = pair_var.name + ".get(0, " + std::to_string(key_size) + ")";
  const code_t cell_count  = cell_var + ".get(" + std::to_string(key_size) + ", " + std::to_string(count_size) + ")";
  const code_t pair_count  = pair_var.name + ".get_little_endian(" + std::to_string(key_size) + ", " + std::to_string(count_size) + ")";
  const code_t count_range = std::to_string(key_size) + ", " + std::to_string(count_size);

  coder.indent();
  coder << "if (" << cell_key << " == " << pair_key << ") {\n";
  coder.inc();
  coder.indent();
  coder << cell_var << ".set(" << count_range << ", " << cell_count << " + " << pair_count << ");\n";
  coder.indent();
  coder << pair_var.name << " = buffer_t(" << pair_size << ");\n";
  coder.dec();
  coder.indent();
  coder << "} else if (" << (node->get_evict() ? "true" : cell_count + " < " + pair_count) << ") {\n";
  coder.inc();
  // Each side's count changes byte order as it changes hands.
  coder.indent();
  coder << cell_var << ".set_little_endian(" << count_range << ", " << cell_count << ");\n";
  coder.indent();
  coder << "std::swap(" << cell_var << ", " << pair_var.name << ");\n";
  coder.indent();
  coder << cell_var << ".set(" << count_range << ", " << cell_var << ".get_little_endian(" << count_range << "));\n";
  coder.dec();
  coder.indent();
  coder << "}\n";

  coder.indent();
  coder << "state->" << vector_register->id << ".put(" << transpiler.transpile(index) << ", " << cell_var << ");\n";

  bind_buffer(pair_var.name, pair_out);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::VectorIncOrSwap *node) {
  coder_t &coder = get_current_coder();

  const code_t vecname                 = "cpu_vector_" + std::to_string(node->get_vector_addr());
  const klee::ref<klee::Expr> pair_in  = node->get_pair_in();
  const klee::ref<klee::Expr> pair_out = node->get_pair_out();

  const var_t pair_var = transpile_buffer_decl_and_set(coder, "pair", pair_in, true, true);

  coder.indent();
  coder << "libnf::vector_inc_or_swap(state->" << vecname << ", " << transpiler.transpile(node->get_index()) << ", " << pair_var.name << ".data, "
        << transpiler.transpile(node->get_key_size()) << ", " << transpiler.transpile(node->get_value_size()) << ", "
        << transpiler.transpile(node->get_evict()) << ");\n";

  bind_buffer(pair_var.name, pair_out);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::VectorPeriodicClear *node) {
  coder_t &coder = get_current_coder();

  const code_t vecname = "cpu_vector_" + std::to_string(node->get_vector_addr());

  coder.indent();
  coder << "libnf::vector_periodic_clear(state->" << vecname << ", " << transpiler.transpile(node->get_time()) << ", "
        << transpiler.transpile(node->get_interval()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Crc32HasherInit *node) {
  const code_t name                           = "crc32_hasher_" + std::to_string(node->get_hasher());
  const LibBDD::crc32_hasher_config_t &config = node->get_config();

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "CRC32 " << name << ";\n";

  const auto hex = [](u32 value) {
    std::stringstream ss;
    ss << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
    return ss.str();
  };

  coder_t member_init_list;
  member_init_list << name << "(libnf::crc32_config{\"\", " << hex(config.polynomial) << ", " << (config.reversed ? "true" : "false") << ", "
                   << hex(config.init) << ", " << hex(config.xor_out) << "})";
  state_member_init_list.push_back(member_init_list.dump());

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::Crc32HasherHash *node) {
  coder_t &coder = get_current_coder();

  const code_t name                = "crc32_hasher_" + std::to_string(node->get_hasher());
  const klee::ref<klee::Expr> hash = node->get_hash();
  const var_t data_var             = transpile_buffer_decl_and_set(coder, "hash_data", node->get_in(), true, true);
  const var_t hash_var             = alloc_var("hash", hash, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << hash_var.name << " = state->" << name << ".hash(" << data_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterLookup *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> index = node->get_index();
  const klee::ref<klee::Expr> value = node->get_value();

  const Tofino::VectorRegister *vector_register = get_unique_tofino_ds_from_obj<Tofino::VectorRegister>(ep, obj);

  if (!vector_register->is_paired() && value->getWidth() <= 64 && vector_holds_numbers(ep, obj)) {
    const code_t cell = create_unique_name(vector_register->id + "_cell");
    coder.indent();
    coder << "buffer_t " << cell << ";\n";
    coder.indent();
    coder << "state->" << vector_register->id << ".get(" << transpiler.transpile(index) << ", " << cell << ");\n";

    const var_t number = alloc_var("value", value, {}, NO_OPTION);
    coder.indent();
    coder << Transpiler::type_from_expr(value) << " " << number.name << " = " << cell << ".get(0, " << value->getWidth() / 8 << ");\n";
    return EPVisitor::Action::doChildren;
  }

  var_t value_var = alloc_var("value", value, {}, IS_BUFFER);

  coder.indent();
  coder << "buffer_t " << value_var.name << ";\n";

  coder.indent();
  coder << "state->" << vector_register->id << ".get(";
  coder << transpiler.transpile(index);
  coder << ", " << value_var.name;
  coder << ");\n";

  if (vector_register->is_paired()) {
    // The buffer is the NF's memory: a number's bytes go lowest first.
    const std::array<bool, 2> numbers = paired_fields_are_numbers(ep, obj);
    const bytes_t field_size          = value->getWidth() / 16;
    for (unsigned field = 0; field < 2; field++) {
      if (numbers[field]) {
        coder.indent();
        coder << value_var.name << ".set_little_endian(" << field * field_size << ", " << field_size << ", " << value_var.name << ".get("
              << field * field_size << ", " << field_size << "));\n";
      }
    }
  }

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                      = node->get_obj();
  const klee::ref<klee::Expr> index     = node->get_index();
  const klee::ref<klee::Expr> old_value = node->get_old_value();
  const klee::ref<klee::Expr> new_value = node->get_new_value();

  const Tofino::VectorRegister *vector_register = get_unique_tofino_ds_from_obj<Tofino::VectorRegister>(ep, obj);

  // A cell computed from a number (a counter) is written big-endian, as the data plane holds
  // numbers; one copied from the packet (a stored value) is bytes in the NF's order.
  const bytes_t size = new_value->getWidth() / 8;

  // The value read before the write is the data plane's when its borrow ran there; a write-only
  // borrow is ignored there (VectorWrite has the same case), so it is read here when the new
  // value is computed from it or something later needs it (an initialization writes constants:
  // reading first would cost a switch read per cell for nothing).
  const auto uses_old_value = [&]() {
    const std::unordered_set<std::string> old_symbols = symbol_t::get_symbols_names(old_value);
    for (const std::string &symbol : symbol_t::get_symbols_names(new_value)) {
      if (old_symbols.contains(symbol)) {
        return true;
      }
    }
    const BDDNode *next = node->get_node()->get_next();
    return next &&
           std::any_of(old_symbols.begin(), old_symbols.end(), [&](const std::string &symbol) { return next->is_symbol_used_in_subtree(symbol); });
  };
  const bytes_t field_size = size / 2;
  std::vector<klee::ref<klee::Expr>> written_bytes;
  std::array<bool, 2> field_is_number = {false, false};
  if (vector_register->is_paired()) {
    written_bytes   = bytes_in_expr(new_value, true);
    field_is_number = paired_fields_are_numbers(ep, obj);
  }

  if (!vars.get(old_value, TRANSPILER_OPT_NO_OPTION).has_value() && uses_old_value()) {
    const code_t old_cells = create_unique_name(vector_register->id + "_old_cell");
    coder.indent();
    coder << "buffer_t " << old_cells << "(" << size << ");\n";
    coder.indent();
    coder << "state->" << vector_register->id << ".get(" << transpiler.transpile(index) << ", " << old_cells << ");\n";
    if (vector_register->is_paired()) {
      const var_t old_var = alloc_var(vector_register->id + "_old", old_value, {}, NO_OPTION);
      coder.indent();
      coder << Transpiler::type_from_expr(old_value) << " " << old_var.name << " = ";
      for (unsigned field = 0; field < 2; field++) {
        coder << (field ? " | (" : "") << "(u64)" << old_cells << (field_is_number[field] ? ".get(" : ".get_little_endian(") << field * field_size
              << ", " << field_size << ")" << (field ? " << " + std::to_string(field_size * 8) + ")" : "");
      }
      coder << ";\n";
    } else if (size <= 8) {
      const var_t old_var = alloc_var(vector_register->id + "_old", old_value, {}, NO_OPTION);
      coder.indent();
      coder << Transpiler::type_from_expr(old_value) << " " << old_var.name << " = " << old_cells << ".get(0, " << size << ");\n";
    } else {
      alloc_var(old_cells, old_value, {}, IS_BUFFER | SKIP_ALLOC);
    }
  }

  if (vector_register->is_paired()) {
    const code_t entry = create_unique_name(vector_register->id + "_value");
    coder.indent();
    coder << "buffer_t " << entry << "(" << size << ");\n";
    std::vector<code_t> bytes;
    for (klee::ref<klee::Expr> byte : written_bytes) {
      bytes.push_back(transpiler.transpile(byte));
    }
    for (unsigned field = 0; field < 2; field++) {
      for (bytes_t i = 0; i < field_size; i++) {
        // A number's lowest byte is the first in the NF's memory and the last on the switch.
        const bytes_t at = field * field_size + (field_is_number[field] ? field_size - 1 - i : i);
        coder.indent();
        coder << entry << "[" << at << "] = " << bytes[field * field_size + i] << ";\n";
      }
    }
    coder.indent();
    coder << "state->" << vector_register->id << ".put(" << transpiler.transpile(index) << ", " << entry << ");\n";
    return EPVisitor::Action::doChildren;
  }

  if (vector_register->values_sizes.size() > 1 && !is_from_packet(new_value) && !is_constant(new_value)) {
    const code_t cell = create_unique_name(vector_register->id + "_value");
    coder.indent();
    coder << "buffer_t " << cell << "(" << size << ");\n";
    const std::vector<klee::ref<klee::Expr>> bytes = bytes_in_expr(new_value, true);
    bytes_t offset                                 = 0;
    for (const bits_t register_size : vector_register->values_sizes) {
      const bytes_t register_bytes = register_size / 8;
      for (bytes_t i = 0; i < register_bytes; i++) {
        // A number's lowest byte is the first in the NF's memory and the last on the switch.
        coder.indent();
        coder << cell << "[" << offset + register_bytes - 1 - i << "] = " << transpiler.transpile(bytes[offset + i]) << ";\n";
      }
      offset += register_bytes;
    }
    coder.indent();
    coder << "state->" << vector_register->id << ".put(" << transpiler.transpile(index) << ", " << cell << ");\n";
    return EPVisitor::Action::doChildren;
  }

  const var_t value_var = transpile_buffer_decl_and_set(coder, vector_register->id + "_value", new_value, true);

  coder.indent();
  coder << "state->" << vector_register->id << ".put(";
  coder << transpiler.transpile(index);
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableAllocate *node) {
  const addr_t obj                = node->get_obj();
  const time_ns_t expiration_time = get_expiration_time(ep->get_ctx());

  const Tofino::FCFSCachedTable *fcfs_ct = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedTable>(ep, obj);

  transpile_fcfs_ct_decl(fcfs_ct, expiration_time);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableRead *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();
  const symbol_t &found             = node->get_found();

  const Tofino::FCFSCachedTable *fcfs_ct = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedTable>(ep, obj);

  const var_t key_var   = transpile_buffer_decl_and_set(coder, fcfs_ct->id + "_key", key, true);
  const var_t value_var = alloc_var("value", value, {}, NO_OPTION);
  const var_t found_var = alloc_var("found", found.expr, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  coder << "bool " << found_var.name << " = ";
  coder << "state->" << fcfs_ct->id << ".get(";
  coder << key_var.name;
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableWrite *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();

  const Tofino::FCFSCachedTable *fcfs_ct = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedTable>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, fcfs_ct->id + "_key", key, true);

  coder.indent();
  coder << "state->" << fcfs_ct->id << ".put(";
  coder << key_var.name;
  coder << ", " << transpiler.transpile(value);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node,
                                               const Controller::DataplaneFCFSCachedTableAllocateAndWrite *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();
  const symbol_t &success           = node->get_allocation_successful_symbol();

  const Tofino::FCFSCachedTable *fcfs_ct = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedTable>(ep, obj);

  const var_t key_var     = transpile_buffer_decl_and_set(coder, fcfs_ct->id + "_key", key, true);
  const var_t success_var = alloc_var("success", success.expr, {}, NO_OPTION);
  const var_t value_var   = alloc_var("value", value, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  coder << "bool " << success_var.name << " = ";
  coder << "state->" << fcfs_ct->id << ".allocate_index_and_put(";
  coder << key_var.name;
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node,
                                               const Controller::DataplaneFCFSCachedTableIsIndexAllocated *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> index = node->get_index();
  const symbol_t &is_allocated      = node->get_is_allocated();

  const Tofino::FCFSCachedTable *fcfs_ct = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedTable>(ep, obj);

  const var_t index_var        = alloc_var("index", index, {}, NO_OPTION);
  const var_t is_allocated_var = alloc_var("is_allocated", is_allocated.expr, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << is_allocated_var.name << " = ";
  coder << "state->" << fcfs_ct->id << ".is_index_allocated(";
  coder << index_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetAllocate *node) {
  const addr_t obj                = node->get_obj();
  const time_ns_t expiration_time = get_expiration_time(ep->get_ctx());

  const Tofino::FCFSCachedSet *fcfs_cs = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedSet>(ep, obj);

  transpile_fcfs_cs_decl(fcfs_cs, expiration_time);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetRead *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                = node->get_obj();
  const klee::ref<klee::Expr> key = node->get_key();
  const symbol_t &found           = node->get_found();

  const Tofino::FCFSCachedSet *fcfs_cs = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedSet>(ep, obj);

  const var_t key_var   = transpile_buffer_decl_and_set(coder, fcfs_cs->id + "_key", key, true);
  const var_t found_var = alloc_var("found", found.expr, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << found_var.name << " = ";
  coder << "state->" << fcfs_cs->id << ".get(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetWrite *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                = node->get_obj();
  const klee::ref<klee::Expr> key = node->get_key();

  const Tofino::FCFSCachedSet *fcfs_cs = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedSet>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, fcfs_cs->id + "_key", key, true);

  coder.indent();
  coder << "state->" << fcfs_cs->id << ".put(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetAllocateAndWrite *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                = node->get_obj();
  const klee::ref<klee::Expr> key = node->get_key();
  const symbol_t &success         = node->get_allocation_successful_symbol();

  const Tofino::FCFSCachedSet *fcfs_cs = get_unique_tofino_ds_from_obj<Tofino::FCFSCachedSet>(ep, obj);

  const var_t key_var     = transpile_buffer_decl_and_set(coder, fcfs_cs->id + "_key", key, true);
  const var_t success_var = alloc_var("success", success.expr, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << success_var.name << " = ";
  coder << "state->" << fcfs_cs->id << ".put(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableAllocate *node) {
  const addr_t obj                = node->get_obj();
  const time_ns_t expiration_time = get_expiration_time(ep->get_ctx());

  const Tofino::HHTable *hh_table = get_unique_tofino_ds_from_obj<Tofino::HHTable>(ep, obj);

  transpile_hh_table_decl(hh_table, expiration_time);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableRead *node) {
  coder_t &coder = get_current_coder();
  coder.indent();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();
  const symbol_t &map_has_this_key  = node->get_hit();

  const Tofino::HHTable *hh_table = get_unique_tofino_ds_from_obj<Tofino::HHTable>(ep, obj);

  const var_t key_var   = transpile_buffer_decl_and_set(coder, hh_table->id + "_key", key, true);
  const var_t value_var = alloc_var("value", value, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  const var_t found_var = alloc_var("found", map_has_this_key.expr, {}, NO_OPTION);
  coder << "bool " << found_var.name << " = ";
  coder << "state->" << hh_table->id << ".get(";
  coder << key_var.name;
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableUpdate *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::HHTableUpdate");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableIsIndexAllocated *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::HHTableUpdate");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableDelete *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::HHTableDelete");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableOutOfBandUpdate *node) {
  // Ignore this one, as this is done out of band (as the name implies).
  return EPVisitor::Action::doChildren;
}

// The token bucket kept by the controller itself: libnf's, the very structure the NF's C code
// runs, rather than a hardware meter. Every one of these is the BDD call it came from; the
// allocation goes through sycon's wrapper so the test-only rate and burst apply to it as to a meter
// (qualified: the libnf::TokenBucket argument would otherwise pull libnf's own in by ADL).
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketAllocate *node) {
  const code_t name = "cpu_tb_" + std::to_string(node->get_tb_addr());

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::TokenBucket *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "sycon::tb_allocate(" << transpiler.transpile(node->get_capacity()) << ", " << transpiler.transpile(node->get_rate()) << ", "
          << transpiler.transpile(node->get_burst()) << ", " << transpiler.transpile(node->get_key_size()) << ", &state->" << name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketIsTracing *node) {
  coder_t &coder = get_current_coder();

  const code_t name          = "cpu_tb_" + std::to_string(node->get_tb_addr());
  const var_t key_var        = transpile_buffer_decl_and_set(coder, "tb_key", node->get_key(), true);
  const var_t index_var      = alloc_var("tb_index", node->get_index_out(), {}, NO_OPTION);
  const var_t is_tracing_var = alloc_var("tb_is_tracing", node->get_is_tracing(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << index_var.name << ";\n";
  coder.indent();
  coder << "int " << is_tracing_var.name << " = libnf::tb_is_tracing(state->" << name << ", " << key_var.name << ".data, &" << index_var.name
        << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketTrace *node) {
  coder_t &coder = get_current_coder();

  const code_t name       = "cpu_tb_" + std::to_string(node->get_tb_addr());
  const var_t key_var     = transpile_buffer_decl_and_set(coder, "tb_key", node->get_key(), true);
  const var_t index_var   = alloc_var("tb_index", node->get_index_out(), {}, NO_OPTION);
  const var_t success_var = alloc_var("tb_tracing", node->get_successfuly_tracing(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << index_var.name << ";\n";
  coder.indent();
  coder << "int " << success_var.name << " = libnf::tb_trace(state->" << name << ", " << key_var.name << ".data, "
        << transpiler.transpile(node->get_pkt_len()) << ", " << transpiler.transpile(node->get_time()) << ", &" << index_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketUpdateAndCheck *node) {
  coder_t &coder = get_current_coder();

  const code_t name    = "cpu_tb_" + std::to_string(node->get_tb_addr());
  const var_t pass_var = alloc_var("tb_pass", node->get_pass(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << pass_var.name << " = libnf::tb_update_and_check(state->" << name << ", " << transpiler.transpile(node->get_index()) << ", "
        << transpiler.transpile(node->get_pkt_len()) << ", " << transpiler.transpile(node->get_time()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketExpire *node) {
  coder_t &coder = get_current_coder();

  // The NF passes its expiration time as an argument, the same one the other flow tables retire
  // on; the count of what it freed is not read further down.
  const code_t name               = "cpu_tb_" + std::to_string(node->get_tb_addr());
  const time_ns_t expiration_time = get_expiration_time(ep->get_ctx());

  coder.indent();
  coder << "libnf::tb_expire(state->" << name << ", " << transpiler.transpile(node->get_time()) << ", " << expiration_time << "LL);\n";

  return EPVisitor::Action::doChildren;
}

// The LPM kept by the controller itself: libnf's, the very structure the NF's C code runs (as
// the controller's token bucket), rather than the switch's ternary table.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::LPMAllocate *node) {
  const code_t name = "cpu_lpm_" + std::to_string(node->get_obj());

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::LPM *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::lpm_allocate(" << transpiler.transpile(node->get_capacity()) << ", " << transpiler.transpile(node->get_key_size())
          << ", &state->" << name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::LPMUpdate *node) {
  coder_t &coder = get_current_coder();

  const code_t name      = "cpu_lpm_" + std::to_string(node->get_obj());
  const var_t prefix_var = transpile_buffer_decl_and_set(coder, "lpm_prefix", node->get_prefix(), true, /*memory_image=*/true);

  coder.indent();
  coder << "libnf::lpm_update(state->" << name << ", " << prefix_var.name << ".data, " << transpiler.transpile(node->get_prefixlen()) << ", "
        << transpiler.transpile(node->get_value()) << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::LPMLookup *node) {
  coder_t &coder = get_current_coder();

  const code_t name     = "cpu_lpm_" + std::to_string(node->get_obj());
  const var_t key_var   = transpile_buffer_decl_and_set(coder, "lpm_key", node->get_key(), true, /*memory_image=*/true);
  const var_t value_var = alloc_var("lpm_value", node->get_value(), {}, NO_OPTION);
  const var_t match_var = alloc_var("lpm_match", node->get_match(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << value_var.name << " = 0;\n";
  coder.indent();
  coder << "int " << match_var.name << " = libnf::lpm_lookup(state->" << name << ", " << key_var.name << ".data, &" << value_var.name << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterAllocate *node) {
  const addr_t obj = node->get_obj();

  const Tofino::Meter *meter = get_unique_tofino_ds_from_obj<Tofino::Meter>(ep, obj);

  transpile_meter_decl(ep, meter);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterInsert *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                    = node->get_obj();
  const klee::ref<klee::Expr> success = node->get_success();

  const Tofino::Meter *meter = get_unique_tofino_ds_from_obj<Tofino::Meter>(ep, obj);

  // The dataplane table matches the key field by field; an entry is written with it whole.
  const Call *tb_trace = dynamic_cast<const Call *>(node->get_node());
  assert(tb_trace && "Meter insert node is not a call");
  const klee::ref<klee::Expr> key = tb_trace->get_call().args.at("key").in;

  const var_t key_var     = transpile_buffer_decl_and_set(coder, meter->id + "_key", key, true);
  const var_t success_var = alloc_var("success", success, {}, NO_OPTION);

  coder.indent();
  coder << "bool " << success_var.name << " = ";
  coder << "state->" << meter->id << ".trace(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterIsTracing *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                         = node->get_obj();
  const std::optional<symbol_t> is_tracing = node->get_is_tracing();

  const Tofino::Meter *meter = get_unique_tofino_ds_from_obj<Tofino::Meter>(ep, obj);

  // The dataplane table matches the key field by field; it is looked up whole here, as on insert.
  const Call *tb_is_tracing = dynamic_cast<const Call *>(node->get_node());
  assert(tb_is_tracing && "Meter is-tracing node is not a call");
  const klee::ref<klee::Expr> key = tb_is_tracing->get_call().args.at("key").in;

  const var_t key_var = transpile_buffer_decl_and_set(coder, meter->id + "_key", key, true);

  coder.indent();
  if (is_tracing.has_value()) {
    const var_t is_tracing_var = alloc_var("is_tracing", is_tracing->expr, {}, NO_OPTION);
    coder << "bool " << is_tracing_var.name << " = ";
  }
  coder << "state->" << meter->id << ".is_tracking(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMAllocate *node) {
  const addr_t obj = node->get_obj();

  const Tofino::LPM *lpm = get_unique_tofino_ds_from_obj<Tofino::LPM>(ep, obj);

  transpile_lpm_decl(lpm);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMUpdate *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                      = node->get_obj();
  const klee::ref<klee::Expr> prefix    = node->get_prefix();
  const klee::ref<klee::Expr> prefixlen = node->get_prefixlen();
  const klee::ref<klee::Expr> value     = node->get_value();

  const Tofino::LPM *lpm = get_unique_tofino_ds_from_obj<Tofino::LPM>(ep, obj);

  const var_t prefix_var = transpile_buffer_decl_and_set(coder, lpm->id + "_prefix", prefix, true, /*memory_image=*/true);

  coder.indent();
  coder << "state->" << lpm->id << ".update(";
  coder << prefix_var.name;
  coder << ", " << transpiler.transpile(prefixlen);
  coder << ", " << transpiler.transpile(value);
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMLookup *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                  = node->get_obj();
  const klee::ref<klee::Expr> key   = node->get_key();
  const klee::ref<klee::Expr> value = node->get_value();
  const klee::ref<klee::Expr> match = node->get_match();

  const Tofino::LPM *lpm = get_unique_tofino_ds_from_obj<Tofino::LPM>(ep, obj);

  const var_t key_var   = transpile_buffer_decl_and_set(coder, lpm->id + "_key", key, true);
  const var_t value_var = alloc_var("value", value, {}, NO_OPTION);
  const var_t match_var = alloc_var("match", match, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << value_var.name << ";\n";

  coder.indent();
  coder << "bool " << match_var.name << " = ";
  coder << "state->" << lpm->id << ".lookup(";
  coder << key_var.name;
  coder << ", " << value_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CMSAllocate *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::CMSAllocate");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CMSUpdate *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::CMSUpdate");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CMSQuery *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::CMSQuery");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CMSIncrement *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::CMSIncrement");
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::CMSCountMin *node) {
  coder_t &coder = get_current_coder();
  coder.indent();
  panic("TODO: Controller::CMSCountMin");
  return EPVisitor::Action::doChildren;
}

// A Controller_BloomFilter is a libnf CPU bloom filter (embedded in libsycon), held in the
// controller state. Allocate: add a `libnf::BloomFilter *` state field + libnf::bf_allocate in
// nf_init. Set/Query: materialize the key into a buffer_t (like the map modules) and pass it to
// libnf by its raw `.data` pointer.
EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterAllocate *node) {
  const code_t name = "cpu_bf_" + std::to_string(node->get_bf_addr());

  coder_t &state_fields = get(MARKER_STATE_FIELDS);
  state_fields.indent();
  state_fields << "libnf::BloomFilter *" << name << " = nullptr;\n";

  coder_t &nf_init = get(MARKER_NF_INIT);
  nf_init.indent();
  nf_init << "libnf::bf_allocate(" << transpiler.transpile(node->get_height()) << ", " << transpiler.transpile(node->get_width()) << ", "
          << transpiler.transpile(node->get_key_size()) << ", " << transpiler.transpile(node->get_cleanup_interval()) << ", &state->" << name
          << ");\n";

  // libnf's CPU bloom filter is not self-cleaning (unlike the dataplane bloom's own timer thread),
  // so the controller must call bf_periodic_cleanup itself. The C does this at the top of every
  // nf_process; the offloaded bloom's cleanup node sits in the main pipeline (before offload) and
  // is ignored there, so we instead call it at the top of the controller's nf_process for every
  // offloaded packet. bf_periodic_cleanup is interval-gated internally, so this is cheap.
  coder_t &prologue = get(MARKER_NF_PROCESS_PROLOGUE);
  prologue.indent();
  prologue << "libnf::bf_periodic_cleanup(state->" << name << ", now);\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterSet *node) {
  coder_t &coder = get_current_coder();

  const code_t name   = "cpu_bf_" + std::to_string(node->get_bf_addr());
  const var_t key_var = transpile_buffer_decl_and_set(coder, "bf_key", node->get_key(), true);

  coder.indent();
  coder << "libnf::bf_set(state->" << name << ", " << key_var.name << ".data);\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterQuery *node) {
  coder_t &coder = get_current_coder();

  const code_t name       = "cpu_bf_" + std::to_string(node->get_bf_addr());
  const var_t key_var     = transpile_buffer_decl_and_set(coder, "bf_key", node->get_key(), true);
  const var_t present_var = alloc_var("bf_query", node->get_min_estimate(), {}, NO_OPTION);

  coder.indent();
  coder << "int " << present_var.name << " = libnf::bf_query(state->" << name << ", " << key_var.name << ".data);\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCMSAllocate *node) {
  const addr_t obj                          = node->get_obj();
  const time_ns_t periodic_cleanup_interval = node->get_cleanup_internal();

  const Tofino::CountMinSketch *cms = get_unique_tofino_ds_from_obj<Tofino::CountMinSketch>(ep, obj);

  transpile_cms_decl(cms, periodic_cleanup_interval);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCMSQuery *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                         = node->get_obj();
  const klee::ref<klee::Expr> key          = node->get_key();
  const klee::ref<klee::Expr> min_estimate = node->get_min_estimate();

  const Tofino::CountMinSketch *cms = get_unique_tofino_ds_from_obj<Tofino::CountMinSketch>(ep, obj);

  const var_t key_var          = transpile_buffer_decl_and_set(coder, cms->id + "_key", key, true);
  const var_t min_estimate_var = alloc_var("min_estimate", min_estimate, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << min_estimate_var.name << " = ";
  coder << "state->" << cms->id << ".count_min(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterAllocate *node) {
  const addr_t obj                          = node->get_obj();
  const time_ns_t periodic_cleanup_interval = node->get_cleanup_internal();

  const Tofino::BloomFilter *bf = get_unique_tofino_ds_from_obj<Tofino::BloomFilter>(ep, obj);

  transpile_bf_decl(bf, periodic_cleanup_interval);

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterQuery *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                     = node->get_obj();
  const klee::ref<klee::Expr> key      = node->get_key();
  const klee::ref<klee::Expr> estimate = node->get_estimate();

  const Tofino::BloomFilter *bf = get_unique_tofino_ds_from_obj<Tofino::BloomFilter>(ep, obj);

  const var_t key_var      = transpile_buffer_decl_and_set(coder, bf->id + "_key", key, true);
  const var_t estimate_var = alloc_var("bf_query_estimate", estimate, {}, NO_OPTION);

  coder.indent();
  coder << "u32 " << estimate_var.name << " = ";
  coder << "state->" << bf->id << ".query(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterSet *node) {
  coder_t &coder = get_current_coder();

  const addr_t obj                = node->get_obj();
  const klee::ref<klee::Expr> key = node->get_key();

  const Tofino::BloomFilter *bf = get_unique_tofino_ds_from_obj<Tofino::BloomFilter>(ep, obj);

  const var_t key_var = transpile_buffer_decl_and_set(coder, bf->id + "_key", key, true);

  coder.indent();
  coder << "state->" << bf->id << ".set(";
  coder << key_var.name;
  coder << ");\n";

  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCuckooHashTableAllocate *node) {
  // Actually, no need to do anything at all. This is a 100% dataplane data structure.
  return EPVisitor::Action::doChildren;
}

EPVisitor::Action ControllerSynthesizer::visit(const EP *ep, const EPNode *ep_node,
                                               const Controller::DataplaneExpireItemsSingleMapIteratively *node) {
  todo();
  return EPVisitor::Action::doChildren;
}

ControllerSynthesizer::var_t ControllerSynthesizer::alloc_var(const code_t &proposed_name, klee::ref<klee::Expr> expr, std::optional<addr_t> addr,
                                                              var_alloc_opt_t opt) {
  if ((opt & EXACT_NAME) && !(opt & IS_CPU_HDR_EXTRA)) {
    assert_unique_name(proposed_name);
  }

  const var_t var{
      .name      = (opt & EXACT_NAME) ? proposed_name : create_unique_name(proposed_name),
      .expr      = expr,
      .addr      = addr,
      .is_ptr    = (opt & IS_PTR) != 0,
      .is_buffer = (opt & IS_BUFFER) != 0,
      .is_header = (opt & IS_HEADER) != 0,
  };

  bool skip_alloc = ((opt & SKIP_ALLOC) != 0);

  if (opt & IS_CPU_HDR) {
    var_t cpu_hdr_var = var;

    switch (var.expr->getWidth()) {
    case 8: {
      cpu_hdr_var.name = "cpu_hdr->" + var.name;
    } break;
    case 16: {
      cpu_hdr_var.name = "bswap16(cpu_hdr->" + var.name + ")";
    } break;
    case 32: {
      cpu_hdr_var.name = "bswap32(cpu_hdr->" + var.name + ")";
    } break;
    case 64: {
      cpu_hdr_var.name = "bswap64(cpu_hdr->" + var.name + ")";
    } break;
    default: {
      panic("Unexpected width in cpu hdr (%d bits)", var.expr->getWidth());
    } break;
    }

    if (!skip_alloc) {
      vars.insert_back(cpu_hdr_var);
    }
  } else if (opt & IS_CPU_HDR_EXTRA) {
    var_t cpu_hdr_extra_var = var;

    bits_t width = var.expr->getWidth();
    assert(width % 8 == 0 && "Unexpected width (not a multiple of 8)");
    assert(width >= 8 && "Unexpected width (less than 8)");

    switch (width) {
    case 16: {
      cpu_hdr_extra_var.name = "bswap16(cpu_hdr_extra->" + var.name + ")";
    } break;
    case 32: {
      cpu_hdr_extra_var.name = "bswap32(cpu_hdr_extra->" + var.name + ")";
    } break;
    case 64: {
      cpu_hdr_extra_var.name = "bswap64(cpu_hdr_extra->" + var.name + ")";
    } break;
    default: {
      cpu_hdr_extra_var.name = "cpu_hdr_extra->" + var.name;
    } break;
    }

    // The data plane wrote one bit of this word and left the rest to whatever shared its
    // containers (handoff_layout).
    if (handoff_layout.bool_symbols.contains(var.name)) {
      cpu_hdr_extra_var.name = "(" + cpu_hdr_extra_var.name + " & 1)";
    }

    if (!skip_alloc) {
      vars.insert_back(cpu_hdr_extra_var);
    }
  } else {
    if (!skip_alloc) {
      vars.insert_back(var);
    }
  }

  return var;
}

// What names a cell of a dataplane register the packet has written: the register's object and
// the cell's index, as one expression no BDD value equals.
klee::ref<klee::Expr> ControllerSynthesizer::dataplane_cell_key(addr_t obj, klee::ref<klee::Expr> index) {
  return solver_toolbox.exprBuilder->Concat(index, solver_toolbox.exprBuilder->Constant(obj, 64));
}

// A buffer already declared (a call's in/out argument) now holds the call's output symbol.
void ControllerSynthesizer::bind_buffer(const code_t &name, klee::ref<klee::Expr> expr) {
  vars.insert_back(var_t{
      .name      = name,
      .expr      = expr,
      .addr      = std::nullopt,
      .is_ptr    = false,
      .is_buffer = true,
      .is_header = false,
  });
}

code_t ControllerSynthesizer::create_unique_name(const code_t &prefix) {
  if (reserved_var_names.find(prefix) == reserved_var_names.end()) {
    reserved_var_names[prefix] = 0;
  }

  int &counter = reserved_var_names.at(prefix);

  coder_t coder;
  coder << prefix << "_" << counter;

  counter++;

  return coder.dump();
}

code_t ControllerSynthesizer::assert_unique_name(const code_t &name) {
  if (reserved_var_names.find(name) == reserved_var_names.end()) {
    reserved_var_names[name] = 0;
  }

  if (reserved_var_names.at(name) > 0) {
    dbg_vars();
    panic("Name conflict in ControllerSynthesizer: '%s' already used", name.c_str());
  }

  reserved_var_names[name]++;

  return name;
}

void ControllerSynthesizer::transpile_map_table_decl(const Tofino::MapTable *map_table) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(map_table->id);
  const time_ns_t expiration_time    = get_expiration_time(target_ep->get_ctx());
  const time_ms_t expiration_time_ms = expiration_time / MILLION;
  bool time_aware                    = false;

  state_fields.indent();
  state_fields << "MapTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Table &table : map_table->tables) {
    member_init_list << "\"" << gress() << table.id << "\",";
    if (table.time_aware == Tofino::TimeAware::Yes) {
      time_aware = true;
    }
  }
  member_init_list << "}";

  if (time_aware) {
    member_init_list << ", " << expiration_time_ms << "LL";
  }

  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_cache_table_decl(const Tofino::CacheTable *cache_table) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name = assert_unique_name(cache_table->id);

  state_fields.indent();
  state_fields << "CacheTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Table &table : cache_table->tables) {
    member_init_list << "\"" << gress() << table.id << "\",";
  }
  member_init_list << "}";
  member_init_list << ", \"IngressDeparser." << cache_table->digest.id << "\"";
  member_init_list << ", " << cache_table->capacity;
  if (cache_table->derived_keys && !cache_table->derived_keys->empty()) {
    member_init_list << ", {";
    for (const std::vector<u32> &fields : *cache_table->derived_keys) {
      member_init_list << "{";
      for (const u32 field : fields) {
        member_init_list << field << ",";
      }
      member_init_list << "},";
    }
    member_init_list << "}";
  }
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_decision_tree_tables_decl(const Tofino::DecisionTreeTables *tables) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  // Declared by the first of its trees the NF allocates.
  if (!declared_decision_tree_tables.insert(tables->id).second) {
    return;
  }

  const code_t name = assert_unique_name(tables->id);

  state_fields.indent();
  state_fields << "DecisionTreeTables " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  // One table name per feature, empty where the feature has no table.
  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\", ";
  member_init_list << "{";
  for (const Tofino::DecisionTreeTables::feature_t &feature : tables->features) {
    member_init_list << "\"" << (feature.table ? gress() + feature.table->id : "") << "\",";
  }
  member_init_list << "}, ";
  member_init_list << "\"" << gress() << tables->tree_table.id << "\", ";
  // What each tree is allocated with, in the order of their numbers.
  member_init_list << "{";
  for (const Tofino::DecisionTreeTables::tree_t &tree : tables->trees) {
    member_init_list << "{" << tree.capacity << ", {";
    for (u32 bins : tree.max_bins) {
      member_init_list << bins << ",";
    }
    member_init_list << "}},";
  }
  member_init_list << "}";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_meter_decl(const EP *ep, const Tofino::Meter *meter) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(meter->id);
  const time_ns_t expiration_time    = get_expiration_time(ep->get_ctx());
  const time_ms_t expiration_time_ms = expiration_time / MILLION;

  state_fields.indent();
  state_fields << "Meter " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  // The rate and burst go on every entry the controller writes, and the timeout ages the bucket
  // out: a DirectMeter's bucket is the entry, so there is no index to free.
  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "\"" << gress() << meter->id << "\",";
  member_init_list << meter->rate << "ULL,";
  member_init_list << meter->burst << "ULL,";
  member_init_list << expiration_time_ms << "LL";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_lpm_decl(const Tofino::LPM *lpm) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name = assert_unique_name(lpm->id);

  // A DNS name's prefixes are written in the data plane's piece layout (Tofino::DnsGetResponse).
  state_fields.indent();
  state_fields << (lpm->dns_name_key ? "DnsNameLPM " : "LPM ") << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "\"" << gress() << lpm->id << "\"";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_map_set_table_decl(const Tofino::MapSetTable *map_set_table) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(map_set_table->id);
  const time_ns_t expiration_time    = get_expiration_time(target_ep->get_ctx());
  const time_ms_t expiration_time_ms = expiration_time / MILLION;
  bool time_aware                    = false;

  state_fields.indent();
  state_fields << "MapSetTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Table &table : map_set_table->tables) {
    member_init_list << "\"" << gress() << table.id << "\",";
    if (table.time_aware == Tofino::TimeAware::Yes) {
      time_aware = true;
    }
  }
  member_init_list << "}";

  if (time_aware) {
    member_init_list << ", " << expiration_time_ms << "LL";
  }

  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_guarded_map_table_decl(const Tofino::GuardedMapTable *guarded_map_table) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(guarded_map_table->id);
  const time_ns_t expiration_time    = get_expiration_time(target_ep->get_ctx());
  const time_ms_t expiration_time_ms = expiration_time / MILLION;
  bool time_aware                    = false;

  state_fields.indent();
  state_fields << "GuardedMapTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Table &table : guarded_map_table->tables) {
    member_init_list << "\"" << gress() << table.id << "\",";
    if (table.time_aware == Tofino::TimeAware::Yes) {
      time_aware = true;
    }
  }
  member_init_list << "},";
  member_init_list << "\"" << gress() << guarded_map_table->guard.id << "\"";

  if (time_aware) {
    member_init_list << ", " << expiration_time_ms << "LL";
  }

  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_vector_table_decl(const EP *ep, const Tofino::VectorTable *vector_table) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name = assert_unique_name(vector_table->id);

  state_fields.indent();
  state_fields << "VectorTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  // Only the tables the data plane actually declares. A vector table holds one table per read
  // site, but a site the search placed on the controller has none in the P4, and libsycon aborts
  // in build_table when asked to bind a name that is not there. It matters twice over: VectorTable
  // sums value_size across the list, so a name that is not backed also corrupts the layout.
  //
  // The map, map-set, guarded-map, dchain and hh declarations below list their tables the same way
  // and have the same hole; no shipped solution triggers it today, so it is left as it is.
  std::unordered_set<DS_ID> in_dataplane;
  for (const EPNode *node : ep->get_nodes_by_type({ModuleType::Tofino_VectorTableLookup})) {
    const Tofino::VectorTableLookup *lookup = dynamic_cast<const Tofino::VectorTableLookup *>(node->get_module());
    if (!lookup || lookup->get_id() != vector_table->id) {
      continue;
    }
    if (const Tofino::Table *table = vector_table->get_table(lookup->get_node()->get_id())) {
      in_dataplane.insert(table->id);
    }
  }

  member_init_list << "{";
  for (const Tofino::Table &table : vector_table->tables) {
    if (in_dataplane.find(table.id) == in_dataplane.end()) {
      continue;
    }
    member_init_list << "\"" << gress() << table.id << "\",";
  }
  member_init_list << "}";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_dchain_table_decl(const Tofino::DchainTable *dchain_table, time_ns_t expiration_time) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(dchain_table->id);
  const time_ms_t expiration_time_ms = expiration_time / MILLION;

  state_fields.indent();
  state_fields << "DchainTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Table &table : dchain_table->tables) {
    member_init_list << "\"" << gress() << table.id << "\",";
  }
  member_init_list << "}";
  member_init_list << ", " << expiration_time_ms << "LL";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_vector_register_decl(const Tofino::VectorRegister *vector_register,
                                                           const std::optional<vector_periodic_clear_t> &periodic_clear) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name = assert_unique_name(vector_register->id);

  state_fields.indent();
  state_fields << "VectorRegister " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Register &reg : vector_register->regs) {
    member_init_list << "\"" << gress() << reg.id << "\",";
  }
  member_init_list << "}";
  if (periodic_clear) {
    member_init_list << ", periodic_clear_t{" << periodic_clear->interval / MILLION << "LL, " << periodic_clear->position_in_clearing_order << "}";
  }
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_hh_table_decl(const Tofino::HHTable *hh_table, time_ns_t expiration_time) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(hh_table->id);
  const time_ms_t expiration_time_ms = expiration_time / MILLION;

  state_fields.indent();
  state_fields << "HHTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Table &table : hh_table->tables) {
    member_init_list << "\"" << gress() << table.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", \"" << gress() << hh_table->cached_counters.id << "\"";
  member_init_list << ", {";
  for (const Tofino::Register &cms_row : hh_table->count_min_sketch) {
    member_init_list << "\"" << gress() << cms_row.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", \"" << gress() << hh_table->threshold.id << "\"";
  member_init_list << ", \"IngressDeparser." << hh_table->digest.id << "\"";
  member_init_list << ", " << expiration_time_ms << "LL";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_fcfs_cs_decl(const Tofino::FCFSCachedSet *fcfs_cs, time_ns_t expiration_time) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(fcfs_cs->id);
  const time_ms_t expiration_time_ms = expiration_time / MILLION;

  state_fields.indent();
  state_fields << "FCFSCachedSet " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\"";
  member_init_list << ", {";
  for (const Tofino::Table &table : fcfs_cs->tables) {
    member_init_list << "\"" << gress() << table.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", " << expiration_time_ms << "LL";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_fcfs_ct_decl(const Tofino::FCFSCachedTable *fcfs_ct, time_ns_t expiration_time) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                  = assert_unique_name(fcfs_ct->id);
  const time_ms_t expiration_time_ms = expiration_time / MILLION;

  state_fields.indent();
  state_fields << "FCFSCachedTable " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\"";
  member_init_list << ", {";
  for (const Tofino::Table &table : fcfs_ct->tables) {
    member_init_list << "\"" << gress() << table.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", \"" << gress() << fcfs_ct->reg_liveness.id << "\"";
  member_init_list << ", {";
  for (const Tofino::Register &reg : fcfs_ct->cache_keys) {
    member_init_list << "\"" << gress() << reg.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", " << expiration_time_ms << "LL";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_cms_decl(const Tofino::CountMinSketch *cms, time_ns_t periodic_cleanup_interval) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                            = assert_unique_name(cms->id);
  const time_ms_t periodic_cleanup_interval_ms = periodic_cleanup_interval / MILLION;

  state_fields.indent();
  state_fields << "CountMinSketch " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Register &row : cms->rows) {
    member_init_list << "\"" << gress() << row.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", " << periodic_cleanup_interval_ms << "LL";
  member_init_list << ")";

  state_member_init_list.push_back(member_init_list.dump());
}

void ControllerSynthesizer::transpile_bf_decl(const Tofino::BloomFilter *bf, time_ns_t periodic_cleanup_interval) {
  coder_t &state_fields = get(MARKER_STATE_FIELDS);

  const code_t name                            = assert_unique_name(bf->id);
  const time_ms_t periodic_cleanup_interval_ms = periodic_cleanup_interval / MILLION;

  state_fields.indent();
  state_fields << "BloomFilter " << name << ";\n";

  synapse_data_structures_instances.push_back(name);

  coder_t member_init_list;
  member_init_list << name;
  member_init_list << "(";
  member_init_list << "\"" << name << "\",";
  member_init_list << "{";
  for (const Tofino::Register &row : bf->rows) {
    member_init_list << "\"" << gress() << row.id << "\", ";
  }
  member_init_list << "}";
  member_init_list << ", " << periodic_cleanup_interval_ms << "LL";
  member_init_list << ")";
  state_member_init_list.push_back(member_init_list.dump());
}

// A buffer_t holds either a byte string in memory order (keys and values made of packet/symbol
// bytes: byte i of the buffer is byte i of the expression) or a number, which libsycon and the
// data plane read big-endian (buffer_t::get). Constants were already written big-endian; a
// computed value (e.g. `counter + 1` written back to a register) is numeric as well, and writing
// it byte-wise from its LSB would store it byte-swapped. An expression is numeric unless every
// one of its bytes is a plain byte read.
// Whether a value is a number (a constant, an arithmetic result, a symbol the controller holds
// in a word: an LPM's result, an allocated index) rather than bytes of the packet (a value
// copied from the request). A number goes into a data-plane register big-endian; packet bytes go
// in as they lie. Anything wider than a word is bytes either way.
static bool is_numeric_buffer_value(klee::ref<klee::Expr> expr) {
  if (expr->getWidth() > 64) {
    return false; // Wider than a word: set byte by byte (a 65-byte DNS name prefix).
  }

  const std::unordered_set<std::string> symbols = symbol_t::get_symbols_names(expr);
  const bool packet                             = symbols.contains("packet_chunks");

  if (expr->getKind() == klee::Expr::Concat) {
    // Several symbols side by side is a key: bytes. One symbol read whole is a word the
    // controller holds (a number) unless it is a slice of the packet (bytes).
    return symbols.size() == 1 && !packet;
  }

  if (!packet) {
    return true; // A constant, an arithmetic result, or a byte of a word.
  }

  // A single byte read from the packet is bytes; anything computed from packet bytes
  // (a clock, shifted out of a datagram) is a number.
  return expr->getKind() != klee::Expr::Read;
}

// A buffer of the NF's bytes. A number goes in big-endian, as the data plane holds numbers; a
// memory image (an LPM prefix: whatever bytes the NF keeps at the address it passes) goes in as
// the NF's memory is laid out, first byte first.
ControllerSynthesizer::var_t ControllerSynthesizer::transpile_buffer_decl_and_set(coder_t &coder, const code_t &proposed_name,
                                                                                  klee::ref<klee::Expr> expr, bool skip_alloc, bool memory_image) {
  const bytes_t size = expr->getWidth() / 8;

  // Transpiled before the buffer stands for the expression: a value computed from a cell read
  // right before (a counter's `old + n`) must name that read, not the buffer being filled.
  const bool numeric = !memory_image && is_numeric_buffer_value(expr);
  code_t number;
  std::vector<code_t> bytes;
  std::vector<std::pair<bytes_t, klee::ref<klee::Expr>>> words; // A memory image's parts wider than a byte, with their offsets.
  if (numeric) {
    number = transpiler.transpile(expr);
  } else if (memory_image && expr->getKind() == klee::Expr::Concat) {
    // A struct the NF built from computed words ({key = addr & mask, count = 1}): a
    // byte of such a word is an extract of the whole concat the transpiler cannot name, so each
    // part is written whole at its offset, the lowest part first.
    std::vector<klee::ref<klee::Expr>> parts; // Highest part first.
    const std::function<void(klee::ref<klee::Expr>)> flatten = [&](klee::ref<klee::Expr> e) {
      if (e->getKind() == klee::Expr::Concat) {
        flatten(e->getKid(0));
        flatten(e->getKid(1));
      } else {
        parts.push_back(e);
      }
    };
    flatten(expr);
    bytes_t offset = 0;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
      assert((*it)->getWidth() % 8 == 0 && "A part of a memory image is whole bytes");
      words.emplace_back(offset, *it);
      offset += (*it)->getWidth() / 8;
    }
    if (std::all_of(words.begin(), words.end(), [](const auto &word) { return word.second->getWidth() == 8; })) {
      words.clear(); // Bytes side by side (a key of packet fields): written byte by byte, below.
    }
  }
  if (!numeric && words.empty()) {
    for (klee::ref<klee::Expr> byte : bytes_in_expr(expr, !memory_image)) {
      bytes.push_back(transpiler.transpile(byte));
    }
    assert(size == bytes.size() && "Size mismatch");
  }
  std::vector<std::pair<bytes_t, code_t>> word_codes;
  for (const auto &[offset, word] : words) {
    word_codes.emplace_back(offset, transpiler.transpile(word));
  }

  const var_t var = alloc_var(proposed_name, expr, {}, IS_BUFFER | (skip_alloc ? SKIP_ALLOC : NO_OPTION));

  coder.indent();
  coder << "buffer_t " << var.name << "(" << size << ");\n";

  if (numeric) {
    coder.indent();
    coder << var.name << ".set(0, " << size << ", " << number << ");\n";
    return var;
  }

  if (!words.empty()) {
    for (size_t i = 0; i < words.size(); i++) {
      coder.indent();
      coder << var.name << ".set_little_endian(" << word_codes[i].first << ", " << words[i].second->getWidth() / 8 << ", " << word_codes[i].second
            << ");\n";
    }
    return var;
  }

  for (bytes_t i = 0; i < size; i++) {
    coder.indent();
    coder << var.name << "[" << i << "] = " << bytes[i] << ";\n";
  }

  return var;
}

void ControllerSynthesizer::abort_transaction(coder_t &coder) {
  coder.indent();
  coder << "result.abort_transaction = true;\n";
  coder.indent();
  coder << "cpu_hdr->trigger_dataplane_execution = 1;\n";
  coder.indent();
  coder << "return result;\n";
}

void ControllerSynthesizer::dbg_vars() const {
  std::cerr << "================= Stack ================= \n";
  for (const Stack &stack : vars.get_all()) {
    std::cerr << "------------------------------------------\n";
    for (const var_t &var : stack.get_all()) {
      if (var.is_buffer) {
        std::cerr << "[buffer]";
      }
      if (var.is_ptr) {
        std::cerr << "[ptr]";
      }
      if (var.is_header) {
        std::cerr << "[header]";
      }
      std::cerr << " ";
      std::cerr << var.name;
      std::cerr << ": ";
      std::cerr << expr_to_string(var.expr, true);
      std::cerr << "\n";
    }
  }
  std::cerr << "======================================== \n";
}

void ControllerSynthesizer::log(const EPNode *node) const {
  std::cerr << "[ControllerSynthesizer] ";
  EPVisitor::log(node);
}

} // namespace Controller
} // namespace LibSynapse