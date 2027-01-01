#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/ExecutionPlan.h>

#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

namespace {

// Whether `ds` can be placed after `deps`, or after everything placed since the last
// recirculation when no `deps` are given.
bool can_place(const EP *ep, const BDDNode *node, const DS *ds, const std::optional<std::unordered_set<DS_ID>> &deps) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  return deps ? tofino_ctx->can_place(ep, node, ds, *deps) : tofino_ctx->can_place(ep, node, ds);
}

VectorRegister *build_vector_register(const EP *ep, const BDDNode *node, const vector_register_data_t &data,
                                      const std::optional<std::unordered_set<DS_ID>> &deps) {
  const TofinoContext *tofino_ctx    = ep->get_ctx().get_target_ctx<TofinoContext>();
  const tna_properties_t &properties = tofino_ctx->get_tna().tna_config.properties;

  const std::vector<klee::ref<klee::Expr>> partitions = Register::partition_value(properties, data.value, ep->get_ctx().get_expr_structs());

  std::vector<bits_t> values_sizes;
  for (klee::ref<klee::Expr> partition : partitions) {
    bits_t partition_size = partition->getWidth();
    values_sizes.push_back(partition_size);
  }

  const DS_ID id = TofinoModuleFactory::build_vector_register_id(data.obj);

  if (data.paired && (values_sizes.size() != 2 || values_sizes[0] != values_sizes[1])) {
    return nullptr;
  }

  if ((data.shadowed || data.single_register) && values_sizes.size() != 1) {
    return nullptr;
  }

  VectorRegister *vector_register = new VectorRegister(properties, id, data.capacity, data.index->getWidth(), values_sizes);
  if (data.paired) {
    vector_register->pair_up();
  }
  if (data.shadowed) {
    vector_register->keep_shadow();
  }

  // Every borrow of the vector is a place the program accesses it from, each a table in the
  // register's stage. Some may end up on the controller: an upper bound.
  u32 sites = 0;
  ep->get_bdd()->get_root()->visit_nodes([&](const BDDNode *n) {
    if (n->get_type() == BDDNodeType::Call) {
      const LibBDD::call_t &call = dynamic_cast<const Call *>(n)->get_call();
      if (call.function_name == "vector_borrow" && LibCore::expr_addr_to_obj_addr(call.args.at("vector").expr) == data.obj) {
        sites++;
      }
    }
    return BDDNodeVisitAction::Continue;
  });
  vector_register->set_sites(std::max<u32>(sites, 1));

  if (!can_place(ep, node, vector_register, deps)) {
    delete vector_register;
    vector_register = nullptr;
  }

  return vector_register;
}

VectorRegister *get_vector_register(const EP *ep, const BDDNode *node, const vector_register_data_t &data) {
  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();

  if (!tofino_ctx->get_data_structures().has(data.obj)) {
    return nullptr;
  }

  const std::unordered_set<DS *> &ds = tofino_ctx->get_data_structures().get_ds(data.obj);
  assert(!ds.empty() && "No vector registers found");
  assert(ds.size() == 1);
  DS *vr = *ds.begin();

  assert(vr->type == DSType::VectorRegister && "Unexpected type");
  return dynamic_cast<VectorRegister *>(vr);
}

bool has_expected_layout(const VectorRegister *vector_register, const vector_register_data_t &data) {
  return vector_register->is_paired() == (data.paired || data.shadowed) && (!data.single_register || vector_register->regs.size() == 1);
}

} // namespace

DS_ID TofinoModuleFactory::build_vector_register_id(addr_t obj) { return "vector_register_" + std::to_string(obj); }

std::unordered_set<DS_ID> TofinoModuleFactory::get_register_access_deps(const EP *ep, const BDDNode *node,
                                                                        const std::vector<klee::ref<klee::Expr>> &reads) {
  std::unordered_set<DS_ID> deps = TofinoContext::get_control_deps(ep, node);
  for (klee::ref<klee::Expr> read : reads) {
    if (read.isNull()) {
      continue;
    }
    const std::unordered_set<DS_ID> producers = TofinoContext::get_dataflow_deps(ep, node, read);
    deps.insert(producers.begin(), producers.end());
    if (symbol_t::get_symbols_names(read).contains(ep->get_bdd()->get_device().name)) {
      deps.insert(INGRESS_PORT_TO_NF_DEV_TABLE);
    }
  }
  return deps;
}

VectorRegister *TofinoModuleFactory::build_or_reuse_vector_register(const EP *ep, const BDDNode *node, const vector_register_data_t &data,
                                                                    const std::optional<std::unordered_set<DS_ID>> &deps) {
  VectorRegister *vector_register;

  const Context &ctx  = ep->get_ctx();
  bool already_placed = ctx.check_ds_impl(data.obj, DSImpl::Tofino_VectorRegister);

  if (already_placed) {
    // In place already: usable from here only if it comes after what this point of the program
    // waits for, or can be moved there.
    vector_register = get_vector_register(ep, node, data);
    if (vector_register && (!has_expected_layout(vector_register, data) || !can_place(ep, node, vector_register, deps))) {
      vector_register = nullptr;
    }
  } else {
    vector_register = build_vector_register(ep, node, data, deps);
  }

  return vector_register;
}

bool TofinoModuleFactory::can_build_or_reuse_vector_register(const EP *ep, const BDDNode *node, const vector_register_data_t &data,
                                                             const std::optional<std::unordered_set<DS_ID>> &deps) {
  const Context &ctx       = ep->get_ctx();
  bool regs_already_placed = ctx.check_ds_impl(data.obj, DSImpl::Tofino_VectorRegister);

  if (regs_already_placed) {
    VectorRegister *vector_register = get_vector_register(ep, node, data);
    return vector_register != nullptr && has_expected_layout(vector_register, data) && can_place(ep, node, vector_register, deps);
  }

  VectorRegister *vector_register = build_vector_register(ep, node, data, deps);

  if (vector_register == nullptr) {
    return false;
  }

  delete vector_register;
  return true;
}

} // namespace Tofino
} // namespace LibSynapse