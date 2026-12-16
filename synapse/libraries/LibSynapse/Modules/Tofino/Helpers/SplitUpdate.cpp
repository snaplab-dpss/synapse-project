#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterConditionalUpdate.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterModify.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterReadConditionalIncrement.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterReadConditionalUpdateSingleAction.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterSplitReadWrite.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterTestAndUpdate.h>
#include <LibSynapse/Modules/Tofino/VectorRegisterUpdate.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;

// A packet that reads a cell in one register action and updates it in a later one lets other
// packets read and update the cell in between. Such an update is left to the controller if one
// action could have done both, or if what was read ends up stored somewhere: a stale value would
// then spread to other state. A stale decision on whether to update is tolerated.

namespace {

bool is_read_by_lookup(const EPNode *leaf, const Call *vector_borrow) {
  for (const EPNode *ep_node = leaf; ep_node; ep_node = ep_node->get_prev()) {
    const Module *module = ep_node->get_module();
    if (module && module->get_type() == ModuleType::Tofino_VectorRegisterLookup && module->get_node()->get_id() == vector_borrow->get_id()) {
      return true;
    }
  }
  return false;
}

bool can_one_register_action_read_and_update(const EP *ep, const Call *vector_borrow, const Call *vector_return) {
  if (!vector_borrow->is_vector_borrow_value_tested_before_return()) {
    return TofinoModuleFactory::get_register_modification(TofinoModuleFactory::get_tna(ep), vector_return).has_value();
  }

  return VectorRegisterConditionalUpdateFactory::matches_pattern(ep, vector_borrow) ||
         VectorRegisterTestAndUpdateFactory::matches_pattern(ep, vector_borrow) ||
         VectorRegisterSplitReadWriteFactory::matches_pattern(ep, vector_borrow) ||
         VectorRegisterReadConditionalUpdateSingleActionFactory::matches_pattern(ep, vector_borrow) ||
         VectorRegisterReadConditionalIncrementFactory::matches_pattern(ep, vector_borrow);
}

bool adds_atomically(const TNA &tna, const Call *vector_borrow, const Call *vector_return) {
  if (VectorRegisterModifyFactory::takes(tna, vector_return, VectorRegisterUpdateFactory::value_fits(vector_return))) {
    return TofinoModuleFactory::get_register_modification(tna, vector_return)->kind == RegisterModificationKind::Add;
  }

  klee::ref<klee::Expr> cell    = vector_borrow->get_call().extra_vars.at("borrowed_cell").second;
  klee::ref<klee::Expr> written = vector_return->get_call().args.at("value").in;
  return cell->getWidth() <= tna.tna_config.properties.max_salu_size && LibCore::get_increment_delta(cell, written).has_value();
}

bool must_not_be_split(const EP *ep, const Call *vector_borrow, const Call *vector_return) {
  return can_one_register_action_read_and_update(ep, vector_borrow, vector_return) ||
         vector_borrow->is_vector_borrow_value_stored_on_path_of(vector_return,
                                                                 adds_atomically(TofinoModuleFactory::get_tna(ep), vector_borrow, vector_return));
}

} // namespace

bool TofinoModuleFactory::is_update_forbidden_after_separate_read(const EP *ep, const Call *vector_return) {
  const Call *vector_borrow = vector_return->get_vector_borrow_from_return();
  return is_read_by_lookup(ep->get_active_leaf().node, vector_borrow) && must_not_be_split(ep, vector_borrow, vector_return);
}

bool TofinoModuleFactory::is_update_forbidden_after_separate_read(const EP *ep, const speculations_t &speculations, const Call *vector_return) {
  const Call *vector_borrow                     = vector_return->get_vector_borrow_from_return();
  const speculations_t::node_info_t *speculated = speculations.find_node_info(vector_borrow->get_id());
  const bool is_read_separately                 = speculated ? speculated->module == ModuleType::Tofino_VectorRegisterLookup
                                                             : is_read_by_lookup(ep->get_leaf_ep_node_from_bdd_node(vector_return), vector_borrow);
  return is_read_separately && must_not_be_split(ep, vector_borrow, vector_return);
}

} // namespace Tofino
} // namespace LibSynapse
