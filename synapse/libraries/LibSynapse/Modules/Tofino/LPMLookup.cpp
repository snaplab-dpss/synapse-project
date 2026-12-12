#include <LibSynapse/Modules/Tofino/LPMLookup.h>
#include <LibSynapse/ExecutionPlan.h>

namespace LibSynapse {
namespace Tofino {

using LibBDD::Call;
using LibBDD::call_t;

using LibCore::expr_addr_to_obj_addr;

namespace {

struct lpm_lookup_data_t {
  addr_t obj;
  klee::ref<klee::Expr> original_key;
  std::vector<klee::ref<klee::Expr>> keys;
  klee::ref<klee::Expr> value;
  klee::ref<klee::Expr> match;
};

// A run of the key's bytes that reads a value whole, its top byte first, is one field of the table,
// matched as the value it is. Left as bytes, each a slice of the same field, entries did not match
// what they were installed to (on the model, their masks read back differently per slice).
// The byte of `symbol` that `key` reads, if that is all it is.
std::optional<u64> byte_read(klee::ref<klee::Expr> key, std::string &symbol) {
  if (key->getKind() != klee::Expr::Read || key->getWidth() != 8) {
    return {};
  }
  const LibCore::symbolic_read_t read = *LibCore::get_unique_symbolic_reads(key).begin();
  symbol                              = read.symbol;
  return read.byte;
}

std::vector<klee::ref<klee::Expr>> join_whole_values(const std::vector<klee::ref<klee::Expr>> &keys) {
  std::vector<klee::ref<klee::Expr>> joined;
  size_t i = 0;
  while (i < keys.size()) {
    size_t taken = 1;
    for (size_t run : {4, 2}) {
      if (i + run > keys.size()) {
        continue;
      }
      // The bytes of one symbol from byte run-1 down to byte 0.
      bool whole                  = true;
      klee::ref<klee::Expr> value = keys[i];
      std::string symbol;
      for (size_t j = 0; j < run && whole; j++) {
        std::string read_from;
        const std::optional<u64> byte = byte_read(keys[i + j], read_from);
        whole                         = byte.has_value() && *byte == run - 1 - j && (j == 0 || read_from == symbol);
        symbol                        = read_from;
        if (whole && j > 0) {
          value = LibCore::solver_toolbox.exprBuilder->Concat(value, keys[i + j]);
        }
      }
      if (whole) {
        joined.push_back(value);
        taken = run;
        break;
      }
    }
    if (taken == 1) {
      joined.push_back(keys[i]);
    }
    i += taken;
  }
  return joined;
}

lpm_lookup_data_t get_lpm_lookup_data(const Context &ctx, const Call *lpm_lookup) {
  const call_t &call = lpm_lookup->get_call();
  lpm_lookup_data_t data;
  data.obj          = expr_addr_to_obj_addr(call.args.at("lpm").expr);
  data.original_key = call.args.at("prefix").in;
  data.keys         = Table::build_keys(data.original_key, ctx.get_expr_structs());
  // build_keys lists a key's fields from its top bits down, which for a key read whole from
  // memory (little-endian) is the last field first. The table's fields go in memory order, the
  // order the controller writes a prefix in.
  if (data.keys.size() > 1) {
    const std::vector<LibCore::expr_group_t> first = LibCore::get_expr_groups(data.keys.front());
    const std::vector<LibCore::expr_group_t> last  = LibCore::get_expr_groups(data.keys.back());
    if (first.size() == 1 && last.size() == 1 && first[0].has_symbol && last[0].has_symbol && first[0].symbol == last[0].symbol &&
        first[0].offset > last[0].offset) {
      std::reverse(data.keys.begin(), data.keys.end());
    }
  }
  data.keys  = join_whole_values(data.keys);
  data.value = call.args.at("value_out").out;
  data.match = lpm_lookup->get_local_symbol("lpm_lookup_match").expr;
  return data;
}

} // namespace

std::optional<spec_impl_t> LPMLookupFactory::speculate(const EP *ep, const BDDNode *node, const speculations_t &speculations) const {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *lpm_lookup = dynamic_cast<const Call *>(node);
  const call_t &call     = lpm_lookup->get_call();

  if (call.function_name != "lpm_lookup") {
    return {};
  }

  const lpm_lookup_data_t data = get_lpm_lookup_data(speculations.ctx, lpm_lookup);
  const addr_t obj             = data.obj;

  if (!speculations.ctx.can_impl_ds(obj, DSImpl::Tofino_LPM)) {
    return {};
  }

  if (!can_build_lpm(ep, node, obj, data.original_key, data.keys)) {
    return {};
  }

  Context new_ctx = speculations.ctx;
  new_ctx.save_ds_impl(node->get_id(), obj, DSImpl::Tofino_LPM);

  return spec_impl_t(decide(ep, node), new_ctx);
}

std::vector<impl_t> LPMLookupFactory::process_node(const EP *ep, const BDDNode *node, SymbolManager *symbol_manager) const {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *lpm_lookup = dynamic_cast<const Call *>(node);
  const call_t &call     = lpm_lookup->get_call();

  if (call.function_name != "lpm_lookup") {
    return {};
  }

  const lpm_lookup_data_t data = get_lpm_lookup_data(ep->get_ctx(), lpm_lookup);
  const addr_t obj             = data.obj;

  if (!ep->get_ctx().can_impl_ds(obj, DSImpl::Tofino_LPM)) {
    return {};
  }

  LPM *lpm = build_lpm(ep, node, obj, data.original_key, data.keys);

  if (!lpm) {
    return {};
  }

  Module *module  = new LPMLookup(node, lpm->id, obj, data.original_key, data.keys, data.value, data.match);
  EPNode *ep_node = new EPNode(module);

  std::unique_ptr<EP> new_ep = std::make_unique<EP>(*ep);

  Context &ctx = new_ep->get_mutable_ctx();
  ctx.save_ds_impl(node->get_id(), obj, DSImpl::Tofino_LPM);

  TofinoContext *tofino_ctx = get_mutable_tofino_ctx(new_ep.get());
  tofino_ctx->place(new_ep.get(), node, obj, lpm);

  const EPLeaf leaf(ep_node, node->get_next());
  new_ep->process_leaf(ep_node, {leaf});

  std::vector<impl_t> impls;
  impls.emplace_back(implement(ep, node, std::move(new_ep)));
  return impls;
}

std::unique_ptr<Module> LPMLookupFactory::create(const BDD *bdd, const Context &ctx, const BDDNode *node) const {
  if (node->get_type() != BDDNodeType::Call) {
    return {};
  }

  const Call *lpm_lookup = dynamic_cast<const Call *>(node);
  const call_t &call     = lpm_lookup->get_call();

  if (call.function_name != "lpm_lookup") {
    return {};
  }

  const lpm_lookup_data_t data = get_lpm_lookup_data(ctx, lpm_lookup);
  const addr_t obj             = data.obj;

  if (!ctx.check_ds_impl(obj, DSImpl::Tofino_LPM)) {
    return {};
  }

  const std::unordered_set<Tofino::DS *> ds = ctx.get_target_ctx<TofinoContext>()->get_data_structures().get_ds(obj);
  assert(ds.size() == 1 && "Expected exactly one DS");
  const LPM *lpm = dynamic_cast<const LPM *>(*ds.begin());

  return std::make_unique<LPMLookup>(node, lpm->id, obj, data.original_key, data.keys, data.value, data.match);
}

} // namespace Tofino
} // namespace LibSynapse