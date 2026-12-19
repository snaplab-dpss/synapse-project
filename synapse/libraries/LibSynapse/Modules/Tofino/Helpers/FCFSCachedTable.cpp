#include <LibSynapse/Modules/Tofino/TofinoModule.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/ExecutionPlan.h>

#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

namespace {

FCFSCachedTable *build_fcfs_ct(const EP *ep, const BDDNode *node, DS_ID id, klee::ref<klee::Expr> key, u32 capacity, u32 cache_capacity,
                               bool required_additional_table) {
  const Context &ctx                 = ep->get_ctx();
  const TofinoContext *tofino_ctx    = ctx.get_target_ctx<TofinoContext>();
  const TNA &tna                     = tofino_ctx->get_tna();
  const tna_properties_t &properties = tna.tna_config.properties;

  const std::vector<klee::ref<klee::Expr>> keys = Register::partition_value(properties, key, ctx.get_expr_structs());

  std::vector<bits_t> keys_sizes;
  for (klee::ref<klee::Expr> k : keys) {
    keys_sizes.push_back(k->getWidth());
  }

  FCFSCachedTable *fcfs_ct = new FCFSCachedTable(properties, id, node->get_id(), cache_capacity, capacity, keys_sizes);

  if (required_additional_table) {
    fcfs_ct->add_table(node->get_id());
  }

  if (!tofino_ctx->can_place(ep, node, fcfs_ct)) {
    delete fcfs_ct;
    fcfs_ct = nullptr;
  }

  return fcfs_ct;
}

FCFSCachedTable *internal_get_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj) {
  const Context &ctx              = ep->get_ctx();
  const TofinoContext *tofino_ctx = ctx.get_target_ctx<TofinoContext>();

  if (!tofino_ctx->get_data_structures().has(obj)) {
    return nullptr;
  }

  const std::unordered_set<DS *> &ds = tofino_ctx->get_data_structures().get_ds(obj);

  assert(ds.size() == 1 && "Invalid number of DS");
  assert((*ds.begin())->type == DSType::FCFSCachedTable && "Invalid DS type");

  return dynamic_cast<FCFSCachedTable *>(*ds.begin());
}

FCFSCachedTable *reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, u32 cache_capacity, bool required_additional_table) {
  FCFSCachedTable *fcfs_ct = internal_get_fcfs_ct(ep, node, obj);
  assert(fcfs_ct && "FCFS cached table not found");

  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  assert(!fcfs_ct->has_table(node->get_id()));

  if (fcfs_ct->cache_capacity != cache_capacity) {
    return nullptr;
  }

  std::optional<DS_ID> added_table_id;
  if (!fcfs_ct->has_table(node->get_id()) && required_additional_table) {
    added_table_id = fcfs_ct->add_table(node->get_id());
  }

  std::optional<DS_ID> added_hash_id;
  if (!fcfs_ct->has_hash(node->get_id())) {
    added_hash_id = fcfs_ct->add_hash(node->get_id());
  }

  if (!tofino_ctx->can_place(ep, node, fcfs_ct)) {
    if (added_table_id.has_value()) {
      fcfs_ct->remove_table(added_table_id.value());
    }
    if (added_hash_id.has_value()) {
      fcfs_ct->remove_hash(added_hash_id.value());
    }
    fcfs_ct = nullptr;
  }

  return fcfs_ct;
}

} // namespace

DS_ID TofinoModuleFactory::build_fcfs_ct_id(addr_t obj) { return "fcfs_ct_" + std::to_string(obj); }

FCFSCachedTable *TofinoModuleFactory::build_or_reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity,
                                                             u32 cache_capacity, bool required_additional_table) {
  FCFSCachedTable *fcfs_ct = nullptr;

  const Context &ctx        = ep->get_ctx();
  const bool already_placed = ctx.check_ds_impl(obj, DSImpl::Tofino_FCFSCachedTable);

  if (already_placed) {
    fcfs_ct = reuse_fcfs_ct(ep, node, obj, cache_capacity, required_additional_table);
  } else {
    const DS_ID id = build_fcfs_ct_id(obj);
    fcfs_ct        = build_fcfs_ct(ep, node, id, key, capacity, cache_capacity, required_additional_table);
  }

  return fcfs_ct;
}

bool TofinoModuleFactory::can_reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, u32 cache_capacity, bool required_additional_table) {
  FCFSCachedTable *fcfs_ct = internal_get_fcfs_ct(ep, node, obj);
  assert(fcfs_ct && "FCFS cached table not found");

  const TofinoContext *tofino_ctx = ep->get_ctx().get_target_ctx<TofinoContext>();
  assert(!fcfs_ct->has_table(node->get_id()));

  if (fcfs_ct->cache_capacity != cache_capacity) {
    return false;
  }

  std::unique_ptr<FCFSCachedTable> clone = std::unique_ptr<FCFSCachedTable>(dynamic_cast<FCFSCachedTable *>(fcfs_ct->clone()));
  if (required_additional_table) {
    clone->add_table(node->get_id());
  }
  clone->add_hash(node->get_id());

  return tofino_ctx->can_place(ep, node, clone.get());
}

bool TofinoModuleFactory::can_build_or_reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity,
                                                     u32 cache_capacity, bool required_additional_table) {
  const Context &ctx        = ep->get_ctx();
  const bool already_placed = ctx.check_ds_impl(obj, DSImpl::Tofino_FCFSCachedTable);

  if (already_placed) {
    return can_reuse_fcfs_ct(ep, node, obj, cache_capacity, required_additional_table);
  }

  const DS_ID id           = build_fcfs_ct_id(obj);
  FCFSCachedTable *fcfs_ct = build_fcfs_ct(ep, node, id, key, capacity, cache_capacity, required_additional_table);
  if (!fcfs_ct) {
    return false;
  }

  delete fcfs_ct;
  return true;
}

FCFSCachedTable *TofinoModuleFactory::get_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj) { return internal_get_fcfs_ct(ep, node, obj); }

std::vector<u32> TofinoModuleFactory::enum_fcfs_ct_cache_capacities(u32 capacity) {
  std::vector<u32> capacities;

  // The cache can't be the same size as the total capacity, as we need some indices allocated specifically for the controller.
  // Also check the FCFS Cached Set, in which we allow cache_capacity == capacity.
  for (u32 cache_capacity = 8; cache_capacity <= FCFSCachedSet::MAX_CACHE_CAPACITY && cache_capacity < capacity; cache_capacity *= 2) {
    capacities.push_back(cache_capacity);
  }

  return capacities;
}

hit_rate_t round(hit_rate_t hr) {
  for (int precision = 1; precision <= 6; precision++) {
    double factor        = std::pow(10, precision);
    double rounded_value = std::round(hr.value * factor) / factor;
    std::cerr << "Rounded " << hr << " at precision " << precision << ": " << rounded_value << "\n";
    if (std::abs(rounded_value - hr.value) <= 1e-6) {
      std::cerr << "Final rounded value: " << rounded_value << "\n";
      return hit_rate_t(rounded_value);
    }
  }
  std::cerr << "Final rounded value (no precision match): " << hr << "\n";
  return hr;
}

namespace {
size_t count_ingress_pipes(const EP *ep, const BDDNode *node) {
  std::unordered_set<u16> pipes;
  for (const tofino_port_t &port : TofinoModuleFactory::get_tna(ep).plausible_ingress_ports_in_bdd_node(ep->get_bdd(), node)) {
    pipes.insert(port.pipe);
  }
  return pipes.size();
}
} // namespace

std::optional<controller_state_updates_t> TofinoModuleFactory::get_fcfs_cache_controller_state_updates(const EP *ep, const Context &ctx,
                                                                                                       const BDDNode *hand_off, addr_t map,
                                                                                                       u32 cache_capacity) {
  const LibBDD::bdd_profile_t *bdd_profile = ctx.get_profiler().get_bdd_profile();
  const auto map_stats                     = bdd_profile->stats_per_map.find(map);
  if (map_stats == bdd_profile->stats_per_map.end() || bdd_profile->meta.elapsed == 0) {
    return std::nullopt;
  }

  double elapsed_sec = 0;
  double new_keys    = 0;
  double active_keys = 0;
  for (const LibBDD::bdd_profile_t::map_stats_t::epoch_t &epoch : map_stats->second.epochs) {
    if (!epoch.warmup) {
      elapsed_sec += epoch.dt_ns / 1e9;
      new_keys += epoch.pkts_per_new_flow.size();
      active_keys += epoch.flows * epoch.dt_ns / 1e9;
    }
  }
  if (elapsed_sec == 0) {
    return std::nullopt;
  }
  active_keys /= elapsed_sec;

  double key_pps = 0;
  for (const LibBDD::bdd_profile_t::map_stats_t::node_t &node : map_stats->second.nodes) {
    if (node.flows > 0) {
      key_pps = std::max(key_pps, static_cast<double>(node.pkts) / node.flows / (bdd_profile->meta.elapsed / 1e9));
    }
  }

  // The cache keeps a table per lookup of the map, each written on install and aged out by the controller.
  const double tables = ep->get_bdd()->get_map_gets(map).size();

  // A cache that only a new key fills holds an active key until it leaves: in steady state N active
  // keys share it with the C it holds, and a new key finds its slot taken N/(N+C) of the time.
  return controller_state_updates_t{
      .keys_per_sec_in_profile   = new_keys / elapsed_sec * active_keys / (active_keys + cache_capacity),
      .tables_written_per_key    = tables,
      .tables_expired_per_key    = tables,
      .objs_written_per_key      = {},
      .key_idle_timeout_sec      = ctx.get_expiration_data() ? ctx.get_expiration_data()->expiration_time / 1e9 : 0,
      .key_pps_in_profile        = key_pps,
      .max_key_pps_to_controller = count_ingress_pipes(ep, hand_off) * 1e9 / (FCFS_CACHE_PUNT_GATE_TICKS * FCFS_CACHE_PUNT_GATE_TICK_NS),
      .waiting_packets_lost      = true,
  };
}

hit_rate_t TofinoModuleFactory::get_fcfs_cache_success_rate(const Context &ctx, const BDD *bdd, const BDDNode *map_op, klee::ref<klee::Expr> key,
                                                            u32 cache_capacity) {
  const Profiler &profiler = ctx.get_profiler();

  const flow_stats_t inserted = profiler.get_flow_stats(map_op, key);
  const u32 mask              = cache_capacity - 1;
  assert_or_panic(inserted.crc32_hashes_per_mask.contains(mask), "Failed to find crc32 hash for mask %u", mask);
  const u64 own_slots = inserted.crc32_hashes_per_mask.at(mask);

  const Call *map_call = dynamic_cast<const Call *>(map_op);
  const addr_t map     = LibCore::expr_addr_to_obj_addr(map_call->get_call().args.at("map").expr);

  const Call *busiest_read = map_call;
  for (const Call *map_get : bdd->get_map_gets(map)) {
    if (profiler.get_hr(map_get) > profiler.get_hr(busiest_read)) {
      busiest_read = map_get;
    }
  }
  const flow_stats_t served = profiler.get_flow_stats(busiest_read, busiest_read->get_call().args.at("key").in);

  const hit_rate_t top_k_hr = served.calculate_top_k_hit_rate(own_slots);
  return hit_rate_t((top_k_hr.value + hit_rate_t(own_slots, inserted.flows).value), 2);
}

hit_rate_t TofinoModuleFactory::get_fcfs_ct_cache_hit_rate(const Context &ctx, const BDD *bdd, const BDDNode *map_op, klee::ref<klee::Expr> key,
                                                           u32 cache_capacity) {
  return get_fcfs_cache_success_rate(ctx, bdd, map_op, key, cache_capacity);
}

} // namespace Tofino
} // namespace LibSynapse