#include <LibSynapse/Modules/Tofino/VectorRegisterModify.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterUpdate.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

struct modify_data_t {
  const Call *vector_borrow;
  register_modification_t modification;
  vector_register_data_t reg;
};

std::optional<modify_data_t> get_modify_data(const Context &ctx, const BDDNode *node) {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *vector_return = dynamic_cast<const Call *>(node);
  if (vector_return->get_call().function_name != "vector_return") {
    return {};
  }

  const TNA &tna                                            = ctx.get_target_ctx<TofinoContext>()->get_tna();
  const std::optional<register_modification_t> modification = TofinoModuleFactory::get_register_modification(tna, vector_return);
  if (!modification || !VectorRegisterModifyFactory::takes(tna, vector_return, VectorRegisterUpdateFactory::value_fits(vector_return))) {
    return {};
  }

  const Call *vector_borrow = vector_return->get_vector_borrow_from_return();
  const call_t &borrow      = vector_borrow->get_call();
  const addr_t obj          = expr_addr_to_obj_addr(borrow.args.at("vector").expr);

  return modify_data_t{
      .vector_borrow = vector_borrow,
      .modification  = *modification,
      .reg =
          {
              .obj             = obj,
              .capacity        = static_cast<u32>(ctx.get_vector_config(obj).capacity),
              .index           = borrow.args.at("index").expr,
              .value           = borrow.extra_vars.at("borrowed_cell").second,
              .write_value     = vector_return->get_call().args.at("value").in,
              .actions         = {RegisterActionType::Read, VectorRegisterModify::action_of(modification->kind)},
              .single_register = true,
          },
  };
}

std::unique_ptr<VectorRegisterModify> build(const BDDNode *node, const modify_data_t &data, DS_ID id) {
  const register_modification_t &modification = data.modification;
  return std::make_unique<VectorRegisterModify>(node, id, data.reg.obj, data.reg.index, data.reg.value, modification.kind, modification.operand,
                                                modification.absorbed ? modification.absorbed->get_call().ret : nullptr);
}

} // namespace

RegisterActionType VectorRegisterModify::action_of(RegisterModificationKind kind) {
  switch (kind) {
  case RegisterModificationKind::Add:
    return RegisterActionType::AddValueAndReturnOldValue;
  case RegisterModificationKind::Min:
    return RegisterActionType::MinValue;
  case RegisterModificationKind::Max:
    return RegisterActionType::MaxValue;
  case RegisterModificationKind::Write:
    return RegisterActionType::Swap;
  }
  panic("Unknown register modification");
}

bool VectorRegisterModifyFactory::takes(const TNA &tna, const Call *vector_return, bool plain_update_fits) {
  const std::optional<register_modification_t> modification = get_register_modification(tna, vector_return);
  if (!modification) {
    return false;
  }
  switch (modification->kind) {
  case RegisterModificationKind::Min:
  case RegisterModificationKind::Max:
    return true; // The plain update would write the result of a call that read a cell nothing had read.
  case RegisterModificationKind::Add:
  case RegisterModificationKind::Write:
    return !plain_update_fits || vector_return->is_old_vector_value_read_after_return();
  }
  panic("Unknown register modification");
}

std::optional<spec_impl_t> VectorRegisterModifyFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  const std::optional<modify_data_t> data = get_modify_data(ep->get_ctx(), node);
  if (!data) {
    return {};
  }

  if (!speculations.ctx.can_impl_ds(data->reg.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  if (node->reads_borrowed_value_still_to_be_written(data->modification.operand)) {
    return {};
  }

  if (is_update_forbidden_after_separate_read(ep, speculations, dynamic_cast<const Call *>(node))) {
    return {};
  }

  const std::unordered_set<DS_ID> deps = get_register_access_deps(ep, data->vector_borrow, {data->reg.index, data->modification.operand});
  if (!can_build_or_reuse_vector_register(ep, data->vector_borrow, data->reg, deps)) {
    return {};
  }

  // A register is touched once per pass: a second access is one more lap for this node's traffic.
  const bool requires_recirculation = was_ds_already_used(ep->get_leaf_ep_node_from_bdd_node(node), speculations, node, data->reg.obj,
                                                          DSImpl::Tofino_VectorRegister, build_vector_register_id(data->reg.obj));

  Context new_ctx = speculations.ctx;
  if (requires_recirculation) {
    new_ctx.get_mutable_perf_oracle().add_recirculated_traffic(
        ep->get_speculative_node_egress(new_ctx.get_profiler().get_hr(node), node, speculations));
  }
  new_ctx.save_ds_impl(node->get_id(), data->reg.obj, DSImpl::Tofino_VectorRegister);

  spec_impl_t spec_impl(decide(ep, node), new_ctx);
  spec_impl.recirculated = requires_recirculation;
  return spec_impl;
}

std::vector<impl_t> VectorRegisterModifyFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  const std::optional<modify_data_t> data = get_modify_data(ep->get_ctx(), node);
  if (!data) {
    return {};
  }

  if (!ep->get_ctx().can_impl_ds(data->reg.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  if (node->reads_borrowed_value_still_to_be_written(data->modification.operand)) {
    return decline("the operand reads a cell no register action has read yet");
  }

  if (is_update_forbidden_after_separate_read(ep, dynamic_cast<const Call *>(node))) {
    return decline("the cell was read in an earlier register action");
  }

  const std::unordered_set<DS_ID> deps = get_register_access_deps(ep, node, {data->reg.index, data->modification.operand});
  VectorRegister *vector_register      = build_or_reuse_vector_register(ep, data->vector_borrow, data->reg, deps);
  if (!vector_register) {
    return decline("the register cannot be placed");
  }

  const EPNode *ep_node_leaf = ep->get_active_leaf().node;
  if (ep_node_leaf && was_ds_already_used(ep_node_leaf, vector_register->id)) {
    return decline("the register was already used in this pass");
  }

  EPNode *ep_node = new EPNode(build(node, *data, vector_register->id).release());

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), data->reg.obj, DSImpl::Tofino_VectorRegister);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  std::vector<named_input_t> copied;
  if (!LibCore::is_constant(data->modification.operand)) {
    copied.push_back({"operand", data->modification.operand});
  }
  if (is_register_index_copied(node, data->reg.index)) {
    copied.push_back({"index", data->reg.index});
  }
  std::unordered_set<DS_ID> with_inputs = deps;
  if (!copied.empty() && (!tofino_ctx->place_inputs(new_ep.get(), node, copied, with_inputs) ||
                          !tofino_ctx->can_place(new_ep.get(), node, vector_register, with_inputs))) {
    delete ep_node;
    return decline("the operand or the index has no stage ahead of the register");
  }
  tofino_ctx->place(new_ep.get(), node, data->reg.obj, vector_register, with_inputs);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> VectorRegisterModifyFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  const std::optional<modify_data_t> data = get_modify_data(ctx, node);
  if (!data || !ctx.check_ds_impl(data->reg.obj, DSImpl::Tofino_VectorRegister)) {
    return {};
  }

  const VectorRegister *vector_register = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_single_ds<VectorRegister>(data->reg.obj);
  return build(node, *data, vector_register->id);
}

} // namespace Tofino
} // namespace LibSynapse
