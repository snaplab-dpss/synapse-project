#include <LibSynapse/Modules/Tofino/ComputeTableApproximateSquare.h>
#include <LibSynapse/Modules/Tofino/Helpers/ComputeTableEntries.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

static const char *FN = "approximate_square";

// The table's entries depend on how many bits are kept, so that has to be a constant.
static std::optional<u64> significant_bits(const BDDNode *node) {
  klee::ref<klee::Expr> bits = dynamic_cast<const Call *>(node)->get_call().args.at("significant_bits").expr;
  if (!LibCore::is_constant(bits)) {
    return {};
  }
  const u64 value = LibCore::solver_toolbox.value_from_expr(bits);
  return value == 0 ? std::optional<u64>{} : value;
}

std::optional<spec_impl_t> ApproximateSquareFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (!compute_table_matches(node, FN) || !significant_bits(node)) {
    return {};
  }
  return spec_impl_t(decide(ep, node), speculations.ctx);
}

std::vector<impl_t> ApproximateSquareFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  if (!compute_table_matches(node, FN) || !significant_bits(node)) {
    return {};
  }

  const call_t &call        = dynamic_cast<const Call *>(node)->get_call();
  klee::ref<klee::Expr> in  = call.args.at("x").expr;
  klee::ref<klee::Expr> out = call.ret;

  const std::optional<u64> bits = significant_bits(node);

  auto *module               = new ApproximateSquare(node, std::string(FN) + "_" + std::to_string(node->get_id()), in, out);
  std::unique_ptr<EP> new_ep = build_compute_table_ep(ep, node, module, in, TableMatch::Ternary, approximate_square_entries(in->getWidth(), *bits));
  if (!new_ep) {
    return {};
  }

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> ApproximateSquareFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  if (!compute_table_matches(node, FN) || !significant_bits(node)) {
    return {};
  }
  const call_t &call = dynamic_cast<const Call *>(node)->get_call();
  return std::make_unique<ApproximateSquare>(node, std::string(FN) + "_" + std::to_string(node->get_id()), call.args.at("x").expr, call.ret);
}

} // namespace Tofino
} // namespace LibSynapse
