#include <LibSynapse/Modules/Tofino/ComputeTable.h>
#include <LibSynapse/ExecutionPlan.h>

#include <sstream>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;

bool compute_table_matches(const BDDNode *node, const std::string &fn) {
  if (node->get_type() != BDDNodeType::Call) {
    return false;
  }
  return dynamic_cast<const Call *>(node)->get_call().function_name == fn;
}

namespace {

// What the table computes: the function (the module's table id up to the node), the widths, how it
// matches and its entries.
std::string contents_id(const ComputeTable *module, klee::ref<klee::Expr> in, TableMatch match, const std::vector<table_entry_t> &entries) {
  const std::string &own = module->get_table_id();
  std::stringstream contents;
  contents << in->getWidth() << "," << module->get_out()->getWidth() << "," << static_cast<int>(match);
  for (const table_entry_t &entry : entries) {
    contents << ";" << entry.key << "," << entry.mask << "," << entry.value;
  }
  u64 hash = 14695981039346656037ull; // FNV-1a: the same contents get the same name in every run
  for (char c : contents.str()) {
    hash = (hash ^ static_cast<u8>(c)) * 1099511628211ull;
  }
  std::stringstream id;
  id << own.substr(0, own.rfind('_')) << "_" << std::hex << (hash & 0xffffffffull);
  return id.str();
}

bool applied_on_path(const EP *ep, const DS_ID &table_id) {
  for (const EPNode *prev = ep->get_active_leaf().node; prev; prev = prev->get_prev()) {
    const ComputeTable *table = dynamic_cast<const ComputeTable *>(prev->get_module());
    if (table && table->get_table_id() == table_id) {
      return true;
    }
  }
  return false;
}

} // namespace

std::unique_ptr<EP> build_compute_table_ep(const EP *ep, const BDDNode *node, ComputeTable *module, klee::ref<klee::Expr> in, TableMatch match,
                                           const std::vector<table_entry_t> &entries) {
  const u32 capacity = static_cast<u32>(entries.size()) + 1;

  // Calls of the same function on mutually exclusive paths share one table (a stage holds 16
  // tables over all its paths). A path applies a table at most once, so a call takes the first
  // copy its path does not apply yet and that can be placed after its inputs. Without long
  // branches a table applied from several places must lead to the same next table from each,
  // so every call has its own.
  const std::string shared       = contents_id(module, in, match, entries);
  const TofinoContext *ctx       = ep->get_ctx().get_target_ctx<TofinoContext>();
  const DataStructures &existing = ctx->get_data_structures();
  const bool long_branches       = ctx->get_tna().tna_config.properties.long_branches;
  Table *table                   = nullptr;
  for (size_t copy = 0; !table; copy++) {
    const DS_ID id = shared + "_" + std::to_string(copy);
    if (!existing.has(id)) {
      table = new Table(id, capacity, {in->getWidth()}, {module->get_out()->getWidth()}, TimeAware::No, match, entries);
    } else if (long_branches && !applied_on_path(ep, id) && ctx->can_place(ep, node, existing.get_ds_from_id(id))) {
      table = dynamic_cast<Table *>(existing.get_data_per_id().at(id));
    }
  }
  module->set_table_id(table->id);

  EPNode *ep_node            = new EPNode(module);
  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  TofinoContext *tofino_ctx = new_ep->get_mutable_ctx().get_mutable_target_ctx<TofinoContext>();
  const bool reused         = tofino_ctx->get_data_structures().has(table->id);
  if (reused) {
    // The copied context holds its own copy of the table.
    table = dynamic_cast<Table *>(tofino_ctx->get_data_structures().get_data_per_id().at(table->id));
  }
  std::unordered_set<DS_ID> deps = TofinoContext::get_stateful_deps(new_ep.get(), node);
  if (!tofino_ctx->place_inputs(new_ep.get(), node, {{"key", in}}, deps) || !tofino_ctx->can_place(table, deps)) {
    delete ep_node;
    return nullptr;
  }
  tofino_ctx->place(new_ep.get(), node, node->get_id(), table, deps);
  if (reused) {
    tofino_ctx->share(node->get_id(), table->id);
  }

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  return new_ep;
}

} // namespace Tofino
} // namespace LibSynapse
