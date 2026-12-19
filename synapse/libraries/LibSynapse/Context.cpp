#include <LibSynapse/GlobalStats.h>
#include <LibSynapse/Context.h>
#include <LibSynapse/Walk.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/Modules/Tofino/ParserCondition.h>
#include <LibSynapse/Modules/Tofino/DnsGetResponse.h>
#include <LibBDD/Unroll.h>
#include <LibCore/Solver.h>
#include <LibCore/Expr.h>
#include <LibCore/Debug.h>

#include <fstream>

namespace LibSynapse {

using LibBDD::bdd_node_id_t;
using LibBDD::BDDNodeType;
using LibBDD::BDDNodeVisitAction;
using LibBDD::Branch;
using LibBDD::branch_direction_t;
using LibBDD::Call;
using LibBDD::call_t;
using LibBDD::cookie_t;
using LibBDD::Route;
using LibBDD::RouteOp;
using LibBDD::symbol_translation_t;

using LibCore::expr_addr_to_obj_addr;
using LibCore::expr_to_string;
using LibCore::solver_toolbox;

namespace {

time_ns_t exp_time_from_expire_items_single_map_time(const BDD *bdd, klee::ref<klee::Expr> time) {
  assert(time->getKind() == klee::Expr::Kind::Add && "Invalid time expression");

  klee::ref<klee::Expr> lhs = time->getKid(0);
  klee::ref<klee::Expr> rhs = time->getKid(1);

  assert(lhs->getKind() == klee::Expr::Kind::Constant && "Invalid time expression");

  const symbol_t &time_symbol = bdd->get_time();
  assert(solver_toolbox.are_exprs_always_equal(rhs, time_symbol.expr) && "Invalid time expression");

  const u64 unsigned_exp_time = solver_toolbox.value_from_expr(lhs);
  const time_ns_t exp_time    = ~unsigned_exp_time + 1;

  return exp_time;
}

std::optional<expiration_data_t> build_expiration_data(const BDD *bdd) {
  std::optional<expiration_data_t> expiration_data;

  const BDDNode *root = bdd->get_root();

  root->visit_nodes([&bdd, &expiration_data](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    // expire_items_single_map encodes the window as `now - exp`, so it has to be read back out of
    // the subtraction; tb_expire takes it as an argument and it is already the value we want.
    const bool is_map_expire = call.function_name == "expire_items_single_map";
    const bool is_tb_expire  = call.function_name == "tb_expire";

    if (!is_map_expire && !is_tb_expire) {
      return BDDNodeVisitAction::Continue;
    }

    time_ns_t exp_time;
    if (is_map_expire) {
      klee::ref<klee::Expr> time = call.args.at("time").expr;
      exp_time                   = exp_time_from_expire_items_single_map_time(bdd, time);
    } else {
      klee::ref<klee::Expr> expiration_time = call.args.at("expiration_time").expr;
      exp_time                              = (time_ns_t)solver_toolbox.value_from_expr(expiration_time);
    }

    const symbol_t number_of_freed_flows = call_node->get_local_symbol("number_of_freed_flows");

    const expiration_data_t data{
        .expiration_time       = exp_time,
        .number_of_freed_flows = number_of_freed_flows,
    };

    expiration_data = data;

    return BDDNodeVisitAction::Stop;
  });

  return expiration_data;
}

} // namespace

void Context::bdd_pre_processing_get_coalescing_candidates(const BDD *bdd) {
  const std::vector<Call *> &init = bdd->get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name == "map_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("map_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);

      map_coalescing_objs_t candidate;
      if (bdd->get_map_coalescing_objs(addr, candidate)) {
        S().coalescing_candidates.push_back(candidate);

        if (bdd->is_dchain_used_exclusively_for_linking_maps_with_vectors(candidate.dchain)) {
          S().dchains_used_exclusively_for_linking_maps_with_vectors.insert(candidate.dchain);
        }
      }
    }
  }
}

void Context::bdd_pre_processing_get_dchains_failing_to_allocate_new_index_hit_rates(const BDD *bdd) {
  for (const map_coalescing_objs_t &map_objs : S().coalescing_candidates) {
    const std::vector<branch_direction_t> branches_checking_index_alloc = bdd->find_all_branches_checking_index_alloc(map_objs.dchain);
    for (const branch_direction_t &branch_direction : branches_checking_index_alloc) {
      const BDDNode *failure_node = branch_direction.get_failure_node();
      const hit_rate_t failure_hr = profiler.get_hr(failure_node);
      S().dchains_failing_to_allocate_new_index_hit_rates[map_objs.dchain].push_back(failure_hr);
    }
  }
}

void Context::bdd_pre_processing_get_ds_configs(const BDD *bdd) {
  const std::vector<Call *> &init = bdd->get_init();

  for (const Call *call_node : init) {
    const call_t &call = call_node->get_call();

    if (call.function_name == "map_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("map_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const map_config_t cfg    = get_map_config_from_bdd(*bdd, addr);
      S().map_configs[addr]     = cfg;
      continue;
    }

    if (call.function_name == "vector_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("vector_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const vector_config_t cfg = get_vector_config_from_bdd(*bdd, addr);
      S().vector_configs[addr]  = cfg;
      if (const std::optional<vector_periodic_clear_t> clear = get_vector_periodic_clear_from_bdd(*bdd, addr)) {
        assert_or_panic(clear->interval >= static_cast<time_ns_t>(MILLION), "Unsupported clearing interval: %ld ns", clear->interval);
        S().vector_periodic_clears[addr] = *clear;
      }
      continue;
    }

    if (call.function_name == "crc32_hasher_init") {
      klee::ref<klee::Expr> obj       = call.args.at("hasher").expr;
      const addr_t addr               = expr_addr_to_obj_addr(obj);
      const crc32_hasher_config_t cfg = get_crc32_hasher_config_from_bdd(*bdd, addr);
      S().crc32_hasher_configs[addr]  = cfg;
      continue;
    }

    if (call.function_name == "dchain_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("chain_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const dchain_config_t cfg = get_dchain_config_from_bdd(*bdd, addr);
      S().dchain_configs[addr]  = cfg;
      continue;
    }

    if (call.function_name == "cms_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("cms_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const cms_config_t cfg    = get_cms_config_from_bdd(*bdd, addr);
      S().cms_configs[addr]     = cfg;
      continue;
    }

    if (call.function_name == "bf_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("bf_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const bf_config_t cfg     = get_bf_config_from_bdd(*bdd, addr);
      S().bf_configs[addr]      = cfg;
      continue;
    }

    if (call.function_name == "cht_fill_cht") {
      klee::ref<klee::Expr> obj = call.args.at("cht").expr;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const cht_config_t cfg    = get_cht_config_from_bdd(*bdd, addr);
      S().cht_configs[addr]     = cfg;
      continue;
    }

    if (call.function_name == "tb_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("tb_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const tb_config_t cfg     = get_tb_config_from_bdd(*bdd, addr);
      S().tb_configs[addr]      = cfg;
      continue;
    }

    if (call.function_name == "lpm_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("lpm_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const lpm_config_t cfg    = get_lpm_config_from_bdd(*bdd, addr);
      S().lpm_configs[addr]     = cfg;
      continue;
    }

    if (call.function_name == "cache_allocate") {
      klee::ref<klee::Expr> obj = call.args.at("cache_out").out;
      const addr_t addr         = expr_addr_to_obj_addr(obj);
      const cache_config_t cfg  = get_cache_config_from_bdd(*bdd, addr);
      S().cache_configs[addr]   = cfg;
      continue;
    }

    if (call.function_name == "decision_tree_allocate") {
      klee::ref<klee::Expr> obj       = call.args.at("tree_out").out;
      const addr_t addr               = expr_addr_to_obj_addr(obj);
      S().decision_tree_configs[addr] = get_decision_tree_config_from_bdd(*bdd, addr);
      continue;
    }
  }
}

void Context::bdd_pre_processing_get_structural_fields(const BDD *bdd) {
  bdd->get_root()->visit_nodes([this](const BDDNode *node) {
    if (node->get_type() != BDDNodeType::Call) {
      return BDDNodeVisitAction::Continue;
    }

    const Call *call_node = dynamic_cast<const Call *>(node);
    const call_t &call    = call_node->get_call();

    if (call.function_name == "packet_borrow_next_chunk") {
      expr_struct_t header;
      if (call_node->guess_header_fields_from_packet_borrow(header)) {
        S().expr_structs.push_back(header);
      }
    } else if (call.function_name == "dns_get_response") {
      klee::ref<klee::Expr> name = call.args.at("name").out;
      S().expr_structs.push_back({name, Tofino::DnsGetResponse::name_fields(name)});
      S().dns_names.push_back(name);
    } else if (call.function_name == "vector_borrow") {
      expr_struct_t value_struct;
      if (call_node->guess_value_fields_from_vector_borrow(value_struct)) {
        bool found = false;
        for (expr_struct_t &existing_struct : S().expr_structs) {
          const bool same_expr = solver_toolbox.are_exprs_always_equal(existing_struct.expr, value_struct.expr);

          if (!same_expr) {
            continue;
          }

          found = true;

          if (existing_struct.fields.size() < value_struct.fields.size()) {
            existing_struct.fields = value_struct.fields;
          }

          break;
        }

        if (!found) {
          S().expr_structs.push_back(value_struct);
        }
      }
    }

    return BDDNodeVisitAction::Continue;
  });
}

void Context::bdd_pre_processing_build_tofino_parser(const BDD *bdd) {
  const TargetType type = TargetType::Tofino;

  if (target_ctxs.find(type) == target_ctxs.end()) {
    return;
  }

  Tofino::TofinoContext *tofino_ctx = dynamic_cast<Tofino::TofinoContext *>(target_ctxs.at(type));

  struct parser_operations_t : cookie_t {
    std::vector<const BDDNode *> nodes;

    parser_operations_t() {}
    parser_operations_t(const parser_operations_t &other) : nodes(other.nodes) {}

    const BDDNode *get_last_op(const BDDNode *node, std::optional<bool> &direction) {
      if (nodes.empty()) {
        return nullptr;
      }

      const BDDNode *last_op = nodes.back();

      if (last_op->get_type() == BDDNodeType::Branch) {
        const Branch *branch_node = dynamic_cast<const Branch *>(last_op);

        const BDDNode *on_true  = branch_node->get_on_true();
        const BDDNode *on_false = branch_node->get_on_false();

        if (node->is_reachable(on_true->get_id())) {
          direction = true;
        } else if (node->is_reachable(on_false->get_id())) {
          direction = false;
        } else {
          panic("Invalid parser state: node %lu is not reachable from last parser state %lu", node->get_id(), last_op->get_id());
        }
      }

      return last_op;
    }

    std::unique_ptr<cookie_t> clone() const override { return std::make_unique<parser_operations_t>(*this); }
  };

  bdd->get_root()->visit_nodes(
      [this, tofino_ctx](const BDDNode *node, cookie_t *cookie) {
        parser_operations_t *parser_ops = dynamic_cast<parser_operations_t *>(cookie);

        switch (node->get_type()) {
        case BDDNodeType::Call: {
          const Call *call_node = dynamic_cast<const Call *>(node);
          const call_t &call    = call_node->get_call();

          if (call.function_name == "packet_borrow_next_chunk") {
            klee::ref<klee::Expr> hdr = call.extra_vars.at("the_chunk").second;

            std::optional<bool> direction;
            const BDDNode *last_parser_op = parser_ops->get_last_op(node, direction);

            tofino_ctx->parser_transition(node, hdr, last_parser_op, direction);
            parser_ops->nodes.push_back(node);
          } else if (call.function_name == "dns_get_response") {
            std::optional<bool> direction;
            const BDDNode *last_parser_op = parser_ops->get_last_op(node, direction);

            tofino_ctx->parser_dns_response(node, last_parser_op, direction);
            parser_ops->nodes.push_back(node);
          }

        } break;
        case BDDNodeType::Branch: {
          const Branch *branch_node       = dynamic_cast<const Branch *>(node);
          klee::ref<klee::Expr> condition = branch_node->get_condition();

          if (branch_node->is_parser_condition()) {
            const Tofino::parser_select_t select = Tofino::ParserConditionFactory::build_parser_select(condition);

            std::optional<bool> direction;
            const BDDNode *last_parser_op = parser_ops->get_last_op(node, direction);

            tofino_ctx->parser_select(node, select, last_parser_op, direction);
            parser_ops->nodes.push_back(node);
          }
        } break;
        case BDDNodeType::Route: {
          const Route *route_node = dynamic_cast<const Route *>(node);

          std::optional<bool> direction;
          const BDDNode *last_parser_op = parser_ops->get_last_op(node, direction);

          if (route_node->get_operation() == RouteOp::Drop && last_parser_op && last_parser_op->get_type() == BDDNodeType::Branch) {
            tofino_ctx->parser_reject(node, last_parser_op, direction);
          } else {
            tofino_ctx->parser_accept(node, last_parser_op, direction);
          }

          parser_ops->nodes.push_back(node);
        } break;
        }

        return BDDNodeVisitAction::Continue;
      },
      std::make_unique<parser_operations_t>());
}

void Context::bdd_pre_processing_log() {
  std::cerr << "**********************************************************\n";
  std::cerr << "*                   BDD pre-processing                   *\n";
  std::cerr << "**********************************************************\n";
  std::cerr << "\n";

  std::cerr << "Coalescing candidates:\n";
  for (const map_coalescing_objs_t &candidate : S().coalescing_candidates) {
    std::cerr << "  ";
    std::cerr << " map=" << candidate.map << ", dchain=" << candidate.dchain << ", vectors=[";
    size_t i = 0;
    for (addr_t vector : candidate.vectors) {
      if (i++ > 0) {
        std::cerr << ", ";
      }
      std::cerr << vector;
    }
    std::cerr << "]\n";
  }

  std::cerr << "Dchains used exclusively for linking maps with vectors: [";
  for (const addr_t dchain : S().dchains_used_exclusively_for_linking_maps_with_vectors) {
    std::cerr << dchain << " ";
  }
  std::cerr << "]\n";

  std::cerr << "Hit rates of dchains failing to allocate new index:\n";
  for (const auto &[dchain, hit_rates] : S().dchains_failing_to_allocate_new_index_hit_rates) {
    std::cerr << "  dchain=" << dchain << ", hit rates={";
    size_t i = 0;
    for (hit_rate_t hr : hit_rates) {
      if (i++ > 0) {
        std::cerr << ", ";
      }
      std::cerr << hr.to_string();
    }
    std::cerr << "}\n";
  }

  std::cerr << "\n";
  std::cerr << "Structural estimations:\n";
  for (const expr_struct_t &expr_struct : S().expr_structs) {
    std::cerr << "--------------------------------\n";
    std::cerr << "Expr: " << expr_to_string(expr_struct.expr, true) << "\n";
    std::cerr << "Fields:\n";
    for (const klee::ref<klee::Expr> &field : expr_struct.fields) {
      std::cerr << "  " << expr_to_string(field, true) << "\n";
    }
    std::cerr << "--------------------------------\n";
  }
  std::cerr << "\n";
}

Context::Context(const BDD *bdd, const TargetsView &targets, const targets_config_t &targets_config, const Profiler &_profiler)
    : profiler(_profiler), perf_oracle(targets_config, profiler.get_avg_pkt_bytes(), profiler.get_avg_pps()) {
  S().expiration_data = build_expiration_data(bdd);
  for (const TargetView &target : targets.elements) {
    target_ctxs[target.type] = target.base_ctx->clone();
  }

  const Tofino::TofinoContext *tofino_ctx = get_target_ctx_if_available<Tofino::TofinoContext>();
  if (tofino_ctx && S().expiration_data.has_value()) {
    const time_ns_t expiration_time     = S().expiration_data->expiration_time;
    const time_ns_t min_expiration_time = tofino_ctx->get_tna().tna_config.properties.min_expiration_time * MILLION;

    if (expiration_time < min_expiration_time) {
      panic("Expiration time is too low (%luns < %luns)", expiration_time, min_expiration_time);
    }
  }

  bdd_pre_processing_get_coalescing_candidates(bdd);
  bdd_pre_processing_get_dchains_failing_to_allocate_new_index_hit_rates(bdd);
  bdd_pre_processing_get_ds_configs(bdd);
  bdd_pre_processing_get_structural_fields(bdd);
  bdd_pre_processing_build_tofino_parser(bdd);
  bdd_pre_processing_log();
  get_loops(bdd);
}

Context::Context(const Context &other)
    : profiler(other.profiler), perf_oracle(other.perf_oracle), state(other.state), loops(std::as_const(other.loops)) {
  GlobalStats::num_context_copies++;
  for (auto &target_ctx_pair : other.target_ctxs) {
    target_ctxs[target_ctx_pair.first] = target_ctx_pair.second->clone();
  }
}

Context::Context(Context &&other)
    : profiler(std::move(other.profiler)), perf_oracle(std::move(other.perf_oracle)), state(std::move(other.state)), loops(std::move(other.loops)),
      target_ctxs(std::move(other.target_ctxs)) {}

Context::~Context() {
  for (auto &target_ctx_pair : target_ctxs) {
    if (target_ctx_pair.second) {
      delete target_ctx_pair.second;
      target_ctx_pair.second = nullptr;
    }
  }
}

Context &Context::operator=(const Context &other) {
  if (this == &other) {
    return *this;
  }

  for (auto &[_, ctx_ptr] : target_ctxs) {
    if (ctx_ptr) {
      delete ctx_ptr;
      ctx_ptr = nullptr;
    }
  }

  profiler    = other.profiler;
  perf_oracle = other.perf_oracle;
  state       = other.state;
  loops       = other.loops;

  for (auto &target_ctx_pair : other.target_ctxs) {
    target_ctxs[target_ctx_pair.first] = target_ctx_pair.second->clone();
  }

  return *this;
}

Context &Context::operator=(Context &&other) {
  if (this == &other) {
    return *this;
  }

  for (auto &[_, ctx_ptr] : target_ctxs) {
    if (ctx_ptr) {
      delete ctx_ptr;
      ctx_ptr = nullptr;
    }
  }

  profiler    = std::move(other.profiler);
  perf_oracle = std::move(other.perf_oracle);
  state       = std::move(other.state);
  loops       = std::move(other.loops);
  target_ctxs = std::move(other.target_ctxs);

  return *this;
}

const Profiler &Context::get_profiler() const { return profiler; }
Profiler &Context::get_mutable_profiler() { return profiler; }

const PerfOracle &Context::get_perf_oracle() const { return *perf_oracle; }
PerfOracle &Context::get_mutable_perf_oracle() { return perf_oracle.mutate(); }

const map_config_t &Context::get_map_config(addr_t addr) const {
  assert(S().map_configs.find(addr) != S().map_configs.end() && "Map not found");
  return S().map_configs.at(addr);
}

const vector_config_t &Context::get_vector_config(addr_t addr) const {
  assert(S().vector_configs.find(addr) != S().vector_configs.end() && "Vector not found");
  return S().vector_configs.at(addr);
}

const dchain_config_t &Context::get_dchain_config(addr_t addr) const {
  assert(S().dchain_configs.find(addr) != S().dchain_configs.end() && "Dchain not found");
  return S().dchain_configs.at(addr);
}

const cms_config_t &Context::get_cms_config(addr_t addr) const {
  assert(S().cms_configs.find(addr) != S().cms_configs.end() && "CMS not found");
  return S().cms_configs.at(addr);
}

const crc32_hasher_config_t &Context::get_crc32_hasher_config(addr_t addr) const {
  assert(S().crc32_hasher_configs.find(addr) != S().crc32_hasher_configs.end() && "CRC32 hasher not found");
  return S().crc32_hasher_configs.at(addr);
}

std::optional<vector_periodic_clear_t> Context::get_vector_periodic_clear(addr_t addr) const {
  auto found_it = S().vector_periodic_clears.find(addr);
  if (found_it == S().vector_periodic_clears.end()) {
    return {};
  }
  return found_it->second;
}

const bf_config_t &Context::get_bf_config(addr_t addr) const {
  assert(S().bf_configs.find(addr) != S().bf_configs.end() && "BF not found");
  return S().bf_configs.at(addr);
}

const cht_config_t &Context::get_cht_config(addr_t addr) const {
  assert(S().cht_configs.find(addr) != S().cht_configs.end() && "CHT not found");
  return S().cht_configs.at(addr);
}

const tb_config_t &Context::get_tb_config(addr_t addr) const {
  assert(S().tb_configs.find(addr) != S().tb_configs.end() && "TB not found");
  return S().tb_configs.at(addr);
}

bool Context::is_dns_name(klee::ref<klee::Expr> expr) const {
  for (klee::ref<klee::Expr> name : S().dns_names) {
    if (solver_toolbox.are_exprs_always_equal(name, expr)) {
      return true;
    }
  }
  return false;
}

const lpm_config_t &Context::get_lpm_config(addr_t addr) const {
  assert(S().lpm_configs.find(addr) != S().lpm_configs.end() && "LPM not found");
  return S().lpm_configs.at(addr);
}

const decision_tree_config_t &Context::get_decision_tree_config(addr_t addr) const {
  assert(S().decision_tree_configs.find(addr) != S().decision_tree_configs.end() && "Decision tree not found");
  return S().decision_tree_configs.at(addr);
}

const cache_config_t &Context::get_cache_config(addr_t addr) const {
  assert(S().cache_configs.find(addr) != S().cache_configs.end() && "Cache not found");
  return S().cache_configs.at(addr);
}

std::optional<map_coalescing_objs_t> Context::get_map_coalescing_objs(addr_t obj) const {
  for (const map_coalescing_objs_t &candidate : S().coalescing_candidates) {
    bool match = false;

    match = match || candidate.map == obj;
    match = match || candidate.dchain == obj;
    match = match || candidate.vectors.contains(obj);

    if (match) {
      return candidate;
    }
  }

  return {};
}

bool Context::is_dchain_used_exclusively_for_linking_maps_with_vectors(addr_t dchain) const {
  return S().dchains_used_exclusively_for_linking_maps_with_vectors.contains(dchain);
}

const std::vector<hit_rate_t> &Context::get_failing_to_allocate_new_index_hit_rates(addr_t dchain) const {
  auto found_it = S().dchains_failing_to_allocate_new_index_hit_rates.find(dchain);
  assert(found_it != S().dchains_failing_to_allocate_new_index_hit_rates.end() && "Dchain not found");
  return found_it->second;
}

const std::optional<expiration_data_t> &Context::get_expiration_data() const { return S().expiration_data; }

const std::vector<expr_struct_t> &Context::get_expr_structs() const { return S().expr_structs; }

namespace {

loops_t build_loops(const BDD *bdd) {
  GlobalStats::num_loop_detections++;
  loops_t result;
  result.loops = bdd->detect_loops();
  for (size_t l = 0; l < result.loops.size(); l++) {
    const LibBDD::loop_t &loop = result.loops[l];
    result.body_of.push_back(l);
    for (size_t other = 0; other < l; other++) {
      if (LibBDD::same_body(result.loops[other], loop)) {
        result.body_of[l] = result.body_of[other];
        break;
      }
    }
    for (size_t k = 0; k < loop.iterations.size(); k++) {
      for (size_t b = 0; b < loop.iterations[k].size(); b++) {
        if (loop.iterations[k][b]) {
          result.nodes[*loop.iterations[k][b]].push_back({l, LoopNodeRole::Iteration, k, b});
        }
      }
    }
    for (const LibBDD::loop_step_t &step : loop.steps) {
      result.nodes[step.node].push_back({l, LoopNodeRole::Step, step.after_iteration, step.state});
    }
    for (const std::vector<std::optional<bdd_node_id_t>> &iteration : loop.iterations) {
      for (size_t b = 0; b < iteration.size(); b++) {
        const LibBDD::Call *call = iteration[b] ? dynamic_cast<const LibBDD::Call *>(bdd->get_node_by_id(*iteration[b])) : nullptr;
        if (!call || call->get_call().function_name != loop.body[b].fn) {
          continue; // Folded away, or held inline by a rotate.
        }
        const LibBDD::call_t &op = call->get_call();
        std::vector<klee::ref<klee::Expr>> args;
        if (op.function_name == "rotate_left") {
          args.push_back(op.args.at("x").expr);
        } else {
          args.push_back(op.args.at("a").expr);
          if (op.args.count("b")) {
            args.push_back(op.args.at("b").expr);
          }
        }
        for (size_t i = 0; i < args.size() && i < loop.body[b].operands.size(); i++) {
          std::string symbol;
          if (loop.body[b].operands[i].kind != LibBDD::LoopOperandKind::Outside && LibCore::is_readLSB(args[i], symbol)) {
            result.roles.insert({symbol, loop.body[b].operands[i].index});
          }
        }
      }
    }
    for (bdd_node_id_t node : loop.prefix) {
      result.nodes[node].push_back({l, LoopNodeRole::Prefix, 0, 0});
    }
  }
  for (const auto &[id, entries] : result.nodes) {
    if (const LibBDD::Call *call = dynamic_cast<const LibBDD::Call *>(bdd->get_node_by_id(id))) {
      for (const symbol_t &symbol : call->get_local_symbols().get()) {
        result.producers.insert({symbol.name, id});
      }
      if (LibBDD::is_unrolled_op(call->get_call())) {
        result.values.insert({LibCore::expr_to_string(LibBDD::unrolled_op_value(call->get_call()), true), id});
      }
    }
  }
  if (Walk::enabled()) {
    std::cerr << "[loops] " << result.loops.size() << " loop(s) in the BDD";
    for (size_t l = 0; l < result.loops.size(); l++) {
      const LibBDD::loop_t &loop = result.loops[l];
      std::cerr << "; loop " << l << ": " << loop.iterations.size() << " iterations of " << loop.body.size() << " ops, " << loop.steps.size()
                << " steps, " << loop.prefix.size() << " prefix nodes";
      if (result.body_of[l] != l) {
        std::cerr << ", same body as loop " << result.body_of[l];
      }
    }
    std::cerr << "\n";
  }
  return result;
}

} // namespace

const loops_t &Context::get_loops(const BDD *bdd) const {
  if (!loops->has_value()) {
    loops.set(std::optional<loops_t>(build_loops(bdd)));
  }
  return loops->value();
}

void Context::invalidate_loops() { loops.set(std::optional<loops_t>()); }

namespace {
// The tables a lookup implemented with `impl` keeps its keys in on the switch, as its data structure
// builds them; nothing for an implementation off the switch.
std::optional<switch_lookup_tables_t> get_switch_lookup_tables(DSImpl impl, bool expiring_map) {
  switch (impl) {
  case DSImpl::Tofino_MapTable:
  case DSImpl::Tofino_GuardedMapTable:
    return switch_lookup_tables_t{.tables = 1, .expiring_tables = expiring_map ? 1.0 : 0.0};
  case DSImpl::Tofino_MapSetTable:
  case DSImpl::Tofino_DchainTable:
  case DSImpl::Tofino_FCFSCachedTable:
  case DSImpl::Tofino_FCFSCachedSet:
  case DSImpl::Tofino_HeavyHitterTable:
  case DSImpl::Tofino_Meter: // its bucket lives as long as its entry, which the controller ages out
    return switch_lookup_tables_t{.tables = 1, .expiring_tables = 1};
  case DSImpl::Tofino_VectorTable:
  case DSImpl::Tofino_CacheTable:
    return switch_lookup_tables_t{.tables = 1, .expiring_tables = 0};
  case DSImpl::Tofino_VectorRegister:
  case DSImpl::Tofino_CountMinSketch:
  case DSImpl::Tofino_BloomFilter:
  case DSImpl::Tofino_CuckooHashTable:
  case DSImpl::Tofino_LPM:
  case DSImpl::Tofino_DecisionTreeTables:
    return switch_lookup_tables_t{.tables = 0, .expiring_tables = 0};
  case DSImpl::Controller_Map:
  case DSImpl::Controller_Vector:
  case DSImpl::Controller_DoubleChain:
  case DSImpl::Controller_ConsistentHashTable:
  case DSImpl::Controller_CountMinSketch:
  case DSImpl::Controller_BloomFilter:
  case DSImpl::Controller_TokenBucket:
  case DSImpl::Controller_LPM:
  case DSImpl::Controller_Cache:
  case DSImpl::Controller_DecisionTree:
  case DSImpl::x86_Map:
  case DSImpl::x86_Vector:
  case DSImpl::x86_DoubleChain:
  case DSImpl::x86_ConsistentHashTable:
  case DSImpl::x86_CountMinSketch:
  case DSImpl::x86_TokenBucket:
    return std::nullopt;
  }
  return std::nullopt;
}
} // namespace

void Context::save_ds_impl(bdd_node_id_t node_id, addr_t obj, DSImpl impl) {
  assert(can_impl_ds(obj, impl) && "Incompatible implementation");
  S().ds_impls[obj]                                           = impl;
  S().ds_impls_decisions_per_bdd_node_and_obj[{node_id, obj}] = impl;
  S().ds_usage_counts[{obj, impl}]++;
  if (const std::optional<switch_lookup_tables_t> tables = get_switch_lookup_tables(impl, get_map_coalescing_objs(obj).has_value())) {
    perf_oracle.mutate().add_switch_lookup(node_id, obj, *tables);
  }
}

bool Context::has_ds_impl(addr_t obj) const { return S().ds_impls.find(obj) != S().ds_impls.end(); }
DSImpl Context::get_ds_impl(addr_t obj) const { return S().ds_impls.at(obj); }

bool Context::check_ds_impl(addr_t obj, DSImpl decision) const {
  auto found_it = S().ds_impls.find(obj);
  return found_it != S().ds_impls.end() && found_it->second == decision;
}

bool Context::can_impl_ds(addr_t obj, DSImpl decision) const {
  auto found_it = S().ds_impls.find(obj);
  return found_it == S().ds_impls.end() || found_it->second == decision;
}

const std::unordered_map<addr_t, DSImpl> &Context::get_ds_impls() const { return S().ds_impls; }

std::ostream &operator<<(std::ostream &os, DSImpl impl) {
  switch (impl) {
  case DSImpl::Tofino_MapTable:
    os << "Tofino::MapTable";
    break;
  case DSImpl::Tofino_MapSetTable:
    os << "Tofino::MapSetTable";
    break;
  case DSImpl::Tofino_GuardedMapTable:
    os << "Tofino::GuardedMapTable";
    break;
  case DSImpl::Tofino_VectorTable:
    os << "Tofino::VectorTable";
    break;
  case DSImpl::Tofino_DchainTable:
    os << "Tofino::DchainTable";
    break;
  case DSImpl::Tofino_VectorRegister:
    os << "Tofino::VectorRegister";
    break;
  case DSImpl::Tofino_FCFSCachedTable:
    os << "Tofino::FCFSCachedTable";
    break;
  case DSImpl::Tofino_FCFSCachedSet:
    os << "Tofino::FCFSCachedSet";
    break;
  case DSImpl::Tofino_Meter:
    os << "Tofino::Meter";
    break;
  case DSImpl::Tofino_HeavyHitterTable:
    os << "Tofino::HHTable";
    break;
  case DSImpl::Tofino_CountMinSketch:
    os << "Tofino::CMS";
    break;
  case DSImpl::Tofino_BloomFilter:
    os << "Tofino::BloomFilter";
    break;
  case DSImpl::Tofino_CuckooHashTable:
    os << "Tofino::CuckooHashTable";
    break;
  case DSImpl::Tofino_LPM:
    os << "Tofino::LPM";
    break;
  case DSImpl::Tofino_CacheTable:
    os << "Tofino::CacheTable";
    break;
  case DSImpl::Tofino_DecisionTreeTables:
    os << "Tofino::DecisionTreeTables";
    break;
  case DSImpl::Controller_DoubleChain:
    os << "Controller::Dchain";
    break;
  case DSImpl::Controller_Vector:
    os << "Controller::Vector";
    break;
  case DSImpl::Controller_CountMinSketch:
    os << "Controller::CMS";
    break;
  case DSImpl::Controller_BloomFilter:
    os << "Controller::BloomFilter";
    break;
  case DSImpl::Controller_Map:
    os << "Controller::Map";
    break;
  case DSImpl::Controller_ConsistentHashTable:
    os << "Controller::Cht";
    break;
  case DSImpl::Controller_LPM:
    os << "Controller::LPM";
    break;
  case DSImpl::Controller_Cache:
    os << "Controller::Cache";
    break;
  case DSImpl::Controller_DecisionTree:
    os << "Controller::DecisionTree";
    break;
  case DSImpl::Controller_TokenBucket:
    os << "Controller::TB";
    break;
  case DSImpl::x86_Map:
    os << "x86::Map";
    break;
  case DSImpl::x86_Vector:
    os << "x86::Vector";
    break;
  case DSImpl::x86_DoubleChain:
    os << "x86::Dchain";
    break;
  case DSImpl::x86_CountMinSketch:
    os << "x86::CMS";
    break;
  case DSImpl::x86_ConsistentHashTable:
    os << "x86::Cht";
    break;
  case DSImpl::x86_TokenBucket:
    os << "x86::TB";
    break;
  }
  return os;
}

std::string ds_impl_to_string(DSImpl impl) {
  std::ostringstream oss;
  oss << impl;
  return oss.str();
}

void Context::debug() const {
  std::cerr << "~~~~~~~~~~~~~~~~~~~~~~~~ Context ~~~~~~~~~~~~~~~~~~~~~~~~\n";
  std::cerr << "Implementations: [\n";
  for (const auto &[obj, impl] : S().ds_impls) {
    std::cerr << "    " << obj << ": " << impl << "\n";
  }
  std::cerr << "]\n";

  for (const auto &[target, ctx] : target_ctxs) {
    ctx->debug();
  }

  perf_oracle->debug();

  std::cerr << "\n";
  std::cerr << "~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\n";
}

void Context::translate(SymbolManager *symbol_manager, const std::vector<symbol_translation_t> &translated_symbols) {
  std::unordered_map<std::string, std::string> translations;
  for (const auto &[old_symbol, new_symbol] : translated_symbols) {
    translations[old_symbol.name] = new_symbol.name;
  }

  for (expr_struct_t &expr_struct : S().expr_structs) {
    expr_struct.expr = symbol_manager->translate(expr_struct.expr, translations);
    for (klee::ref<klee::Expr> &field : expr_struct.fields) {
      field = symbol_manager->translate(field, translations);
    }
  }
}

const std::map<std::pair<bdd_node_id_t, addr_t>, DSImpl> &Context::get_ds_impls_decisions_per_bdd_node_and_obj() const {
  return S().ds_impls_decisions_per_bdd_node_and_obj;
}

const std::map<std::pair<addr_t, DSImpl>, u32> &Context::get_ds_usage_counts() const { return S().ds_usage_counts; }

void Context::sync_active_leaf(const EP *ep) {
  for (auto &[_, ctx_ptr] : target_ctxs) {
    ctx_ptr->sync_active_leaf(ep);
  }
}

void Context::dump_targets(const std::filesystem::path &path) const {
  std::ofstream out(path);
  for (const auto &[_, ctx_ptr] : target_ctxs) {
    ctx_ptr->dump(out);
  }
}

} // namespace LibSynapse
