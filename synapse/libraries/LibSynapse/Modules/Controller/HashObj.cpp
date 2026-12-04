#include <LibSynapse/Modules/Controller/HashObj.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Controller {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

bool is_hash_obj(const call_t &call) { return call.function_name == "hash_obj" || call.function_name == "hash_obj_symmetric"; }

std::unique_ptr<HashObj> build(const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const call_t &call = dynamic_cast<const Call *>(node)->get_call();
  if (!is_hash_obj(call)) {
    return {};
  }

  const addr_t obj_addr = expr_addr_to_obj_addr(call.args.at("obj").expr);
  const std::vector<LibBDD::symmetric_pair_t> symmetric_pairs =
      call.function_name == "hash_obj_symmetric" ? LibBDD::get_symmetric_pairs(call) : std::vector<LibBDD::symmetric_pair_t>{};

  return std::make_unique<HashObj>(node, obj_addr, call.args.at("obj").in, call.ret, symmetric_pairs);
}

} // namespace

std::optional<spec_impl_t> HashObjFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (!build(node)) {
    return {};
  }

  return spec_impl_t(decide(ep, node), speculations.ctx);
}

std::vector<impl_t> HashObjFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  std::unique_ptr<HashObj> module = build(node);
  if (!module) {
    return {};
  }

  EPNode *ep_node = new EPNode(module.release());

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> HashObjFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const { return build(node); }

} // namespace Controller
} // namespace LibSynapse
