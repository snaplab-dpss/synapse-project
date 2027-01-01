#include <LibSynapse/Modules/Tofino/TNA/SimplePlacer.h>
#include <LibSynapse/Modules/Tofino/TNA/TNA.h>

namespace LibSynapse {
namespace Tofino {
namespace SimplePlacer {

struct Placement {
  int stage_id;
  bits_t sram;
  bits_t tcam;
  bits_t map_ram;
  bits_t xbar;
  int logical_ids;
  int hash_dist_units = 0;
  int stateful_alus   = 0;
  DS_ID obj;
  DSType type;
};

bool detect_changes_to_already_placed_data_structure(const Pipeline &pipeline, const DS *ds, const std::unordered_set<DS_ID> &deps) {
  const std::vector<std::unordered_set<const DS *>> internal_primitive = ds->get_internal_primitive();

  if (!pipeline.already_requested(ds->id)) {
    return false;
  }

  bool change = false;
  for (const std::unordered_set<const DS *> &independent_data_structures : internal_primitive) {
    for (const DS *independent_ds : independent_data_structures) {
      if (!pipeline.already_placed(independent_ds->id)) {
        change = true;
        break;
      }
    }
  }

  return change;
}

PlacementResult concretize_placements(const Pipeline &pipeline, const PlacementRequest &request, const std::vector<Placement> &placements) {
  PipelineResources resources = *pipeline.resources;

  for (const Placement &placement : placements) {
    assert(placement.stage_id >= 0 && placement.stage_id < static_cast<int>(resources.stages.size()) && "Invalid stage ID in placement");
    Stage &stage = resources.stages[placement.stage_id];

    assert(stage.stage_id == placement.stage_id && "Invalid stage ID");
    assert(stage.available_sram >= placement.sram && "Not enough SRAM");
    assert(stage.available_tcam >= placement.tcam && "Not enough TCAM");
    assert(stage.available_map_ram >= placement.map_ram && "Not enough MAP RAM");
    assert(stage.available_exact_match_xbar >= placement.xbar && "Not enough XBAR");
    assert(stage.available_logical_ids >= placement.logical_ids && "Not enough logical IDs");
    assert(stage.available_hash_dist_units >= placement.hash_dist_units && "Not enough hash distribution units");
    assert(stage.available_stateful_alus >= placement.stateful_alus && "Not enough stateful ALUs");

    stage.available_sram -= placement.sram;
    stage.available_tcam -= placement.tcam;
    stage.available_map_ram -= placement.map_ram;
    stage.available_exact_match_xbar -= placement.xbar;
    stage.available_logical_ids -= placement.logical_ids;
    stage.available_hash_dist_units -= placement.hash_dist_units;
    stage.available_stateful_alus -= placement.stateful_alus;
    stage.data_structures.mutate().insert(placement.obj);

    if (placement.type == DSType::Digest) {
      resources.used_digests++;
    }
  }

  return resources;
}

namespace {

PlacementResult find_placements_of_parts(const Pipeline &pipeline, const DS *ds, const std::unordered_set<DS_ID> &deps,
                                         const std::unordered_set<DS_ID> *parts);

PlacementResult replay_requests_once(const Pipeline &pipeline, const std::vector<PlacementRequest> &requests, DS_ID &ds_with_misplaced_parts);

} // namespace

std::vector<PlacementRequest> merge_requests_of(const DS_ID &ds, const std::vector<PlacementRequest> &requests,
                                                const std::unordered_set<DS_ID> &extra_deps) {
  std::unordered_set<DS_ID> all_deps = extra_deps;
  for (const PlacementRequest &request : requests) {
    if (request.ds == ds) {
      all_deps.insert(request.deps->begin(), request.deps->end());
    }
  }

  std::vector<PlacementRequest> merged;
  bool merged_in = false;
  for (const PlacementRequest &request : requests) {
    if (request.ds != ds) {
      merged.push_back(request);
    } else if (!merged_in) {
      merged.push_back({request.ds, std::make_shared<const std::unordered_set<DS_ID>>(all_deps), request.gress});
      merged_in = true;
    }
  }
  return merged;
}

PlacementResult replay_requests(const Pipeline &pipeline, const std::vector<PlacementRequest> &requests) {
  std::vector<PlacementRequest> current = requests;
  while (true) {
    DS_ID ds_with_misplaced_parts;
    const PlacementResult result = replay_requests_once(pipeline, current, ds_with_misplaced_parts);
    if (result.status == PlacementStatus::Success || ds_with_misplaced_parts.empty()) {
      return result;
    }

    current = merge_requests_of(ds_with_misplaced_parts, current);
  }
}

namespace {

PlacementResult replay_requests_once(const Pipeline &pipeline, const std::vector<PlacementRequest> &requests, DS_ID &ds_with_misplaced_parts) {
  Pipeline clean_slate_pipeline(pipeline.properties, pipeline.data_structures);

  // In dependency order, not request order: an op appended to an action later adds that op's
  // dependencies to the action's request, and those may be requests made after it. Each round
  // replays the first pending request whose dependencies are all placed; when none is, the first
  // pending one goes anyway, and reports what it cannot satisfy.
  std::vector<const PlacementRequest *> pending;
  for (const PlacementRequest &req : requests) {
    pending.push_back(&req);
  }
  while (!pending.empty()) {
    auto ready_it = std::find_if(pending.begin(), pending.end(), [&clean_slate_pipeline](const PlacementRequest *req) {
      return std::all_of(req->deps->begin(), req->deps->end(),
                         [&clean_slate_pipeline](const DS_ID &dep) { return clean_slate_pipeline.already_placed(dep); });
    });
    if (ready_it == pending.end()) {
      ready_it = pending.begin();
    }
    const PlacementRequest &req = **ready_it;
    pending.erase(ready_it);

    const DS *requested_ds                   = clean_slate_pipeline.data_structures.get_ds_from_id(req.ds);
    const std::unordered_set<DS_ID> req_deps = *req.deps;

    // Replay into the gress the request was placed in, and record it, so that the ordering rule
    // in get_soonest_stage_satisfying_all_dependencies can tell the two apart. Without the record
    // this pipeline's request list is empty, every dependency looks same-gress, and an egress
    // table is pushed past the ingress tables it reads -- off the end of the pipeline.
    if (req.gress == Gress::Egress) {
      clean_slate_pipeline.cross_to_egress();
    } else {
      clean_slate_pipeline.back_to_ingress();
    }

    const PlacementResult result = req.primitives_to_place
                                       ? find_placements_of_parts(clean_slate_pipeline, requested_ds, req_deps, req.primitives_to_place.get())
                                       : find_placements(clean_slate_pipeline, requested_ds, req_deps);
    if (result.status != PlacementStatus::Success) {
      if (req.primitives_to_place && result.status == PlacementStatus::InconsistentPlacement) {
        ds_with_misplaced_parts = req.ds;
      }
      return result;
    }

    clean_slate_pipeline.resources.set(*result.resources);
    // Recorded only once placed: were it recorded first, already_requested() would hold for the
    // very request being replayed, and detect_changes_to_already_placed_data_structure() would
    // send this function back into itself.
    clean_slate_pipeline.placement_requests.mutate().push_back(req);
  }

  // The replay leaves the gress wherever the last request put it; restore the caller's.
  if (pipeline.resources->gress == Gress::Egress) {
    clean_slate_pipeline.cross_to_egress();
  } else {
    clean_slate_pipeline.back_to_ingress();
  }

  return *clean_slate_pipeline.resources;
}

} // namespace

PlacementResult clean_slate_placement(const Pipeline &pipeline, const DS *ds, const std::unordered_set<DS_ID> &deps) {
  std::vector<PlacementRequest> requests = *pipeline.placement_requests;
  for (PlacementRequest &req : requests) {
    if (req.ds == ds->id) {
      std::unordered_set<DS_ID> req_deps = *req.deps;
      req_deps.insert(deps.begin(), deps.end());
      req.deps = std::make_shared<const std::unordered_set<DS_ID>>(req_deps);
    }
  }
  return replay_requests(pipeline, requests);
}

namespace {

PlacementResult find_placements_of_parts(const Pipeline &pipeline, const DS *ds, const std::unordered_set<DS_ID> &deps,
                                         const std::unordered_set<DS_ID> *parts) {
  Pipeline snapshot = pipeline;

  std::unordered_set<DS_ID> current_deps = deps;
  int latest_new_stage                   = -1;
  for (const std::unordered_set<const DS *> &level : ds->get_internal_primitive()) {
    std::vector<const DS *> in_order(level.begin(), level.end());
    std::sort(in_order.begin(), in_order.end(), [](const DS *a, const DS *b) { return a->id < b->id; });

    int latest_new_stage_of_level = -1;
    for (const DS *primitive : in_order) {
      if (snapshot.already_placed(primitive->id)) {
        if (snapshot.get_placed_stage(primitive->id) <= latest_new_stage) {
          return PlacementStatus::InconsistentPlacement;
        }
        continue;
      }
      if (parts && !parts->contains(primitive->id)) {
        continue;
      }
      const PlacementResult result = find_placements(snapshot, primitive, current_deps);
      if (result.status != PlacementStatus::Success) {
        return result;
      }
      snapshot.resources.set(*result.resources);
      latest_new_stage_of_level = std::max(latest_new_stage_of_level, snapshot.get_last_placed_stage(primitive->id));
    }
    latest_new_stage = std::max(latest_new_stage, latest_new_stage_of_level);

    for (const DS *primitive : in_order) {
      if (snapshot.already_placed(primitive->id)) {
        current_deps.insert(primitive->id);
      }
    }
  }

  return *snapshot.resources;
}

} // namespace

PlacementResult find_placements(const Pipeline &pipeline, const DS *ds, const std::unordered_set<DS_ID> &deps) {
  if (ds->primitive) {
    PlacementResult result;
    switch (ds->type) {
    case DSType::Table:
      result = find_placements_table(pipeline, dynamic_cast<const Table *>(ds), deps);
      break;
    case DSType::Register:
      result = find_placements_reg(pipeline, dynamic_cast<const Register *>(ds), deps);
      break;
    case DSType::Meter:
      result = find_placements_meter(pipeline, dynamic_cast<const Meter *>(ds), deps);
      break;
    case DSType::Hash:
      result = find_placements_hash(pipeline, dynamic_cast<const Hash *>(ds), deps);
      break;
    case DSType::Digest:
      result = find_placements_digest(pipeline, dynamic_cast<const Digest *>(ds), deps);
      break;
    case DSType::ComputeAction:
      result = find_placements_compute_action(pipeline, dynamic_cast<const ComputeAction *>(ds), deps);
      break;
    case DSType::LPM:
      result = find_placements_lpm(pipeline, dynamic_cast<const LPM *>(ds), deps);
      break;
    default:
      panic("Unhandled DS type: %s", ds->id.c_str());
    }
    return result;
  }

  if (detect_changes_to_already_placed_data_structure(pipeline, ds, deps)) {
    const PlacementResult added = find_placements_of_parts(pipeline, ds, deps, nullptr);
    return added.status == PlacementStatus::Success ? added : clean_slate_placement(pipeline, ds, deps);
  }

  Pipeline snapshot = pipeline;

  std::unordered_set<DS_ID> current_deps = deps;
  for (const std::unordered_set<const DS *> &independent_data_structures : ds->get_internal_primitive()) {
    std::unordered_set<DS_ID> new_deps;

    // In id order: the first-fit packing depends on the order, and a set of pointers would give a different one every run.
    std::vector<const DS *> in_order(independent_data_structures.begin(), independent_data_structures.end());
    std::sort(in_order.begin(), in_order.end(), [](const DS *a, const DS *b) { return a->id < b->id; });

    for (const DS *independent_ds : in_order) {
      const PlacementResult result = find_placements(snapshot, independent_ds, current_deps);
      if (result.status != PlacementStatus::Success) {
        return result;
      }

      snapshot.resources.set(*result.resources);
      new_deps.insert(independent_ds->id);
    }

    current_deps.insert(new_deps.begin(), new_deps.end());
  }

  return *snapshot.resources;
}

PlacementResult find_placements_table(const Pipeline &pipeline, const Table *table, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(table->id) && "Table already placed");

  if (static_cast<int>(table->keys.size()) > pipeline.properties.max_exact_match_keys) {
    return PlacementStatus::TooManyKeys;
  }

  if (table->get_match_xbar_consume() > pipeline.properties.exact_match_xbar_per_stage) {
    return PlacementStatus::XBarConsumptionExceedsLimit;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);

  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  bits_t requested_sram = align_to_byte(table->get_consumed_sram());
  bits_t requested_xbar = align_to_byte(table->get_match_xbar_consume());

  std::vector<Placement> placements;

  for (const Stage &stage : pipeline.resources->stages) {
    if (stage.stage_id < soonest_stage_id) {
      continue;
    }

    if (stage.available_sram == 0) {
      continue;
    }

    if (requested_xbar > stage.available_exact_match_xbar) {
      continue;
    }

    if (stage.available_logical_ids == 0) {
      continue;
    }

    // This is not actually how it happens, but this is a VERY simple placer.
    bits_t amount_placed = std::min(requested_sram, stage.available_sram);

    const Placement placement = {
        .stage_id    = stage.stage_id,
        .sram        = amount_placed,
        .tcam        = 0,
        .map_ram     = 0,
        .xbar        = requested_xbar,
        .logical_ids = 1,
        .obj         = table->id,
        .type        = table->type,
    };

    requested_sram -= amount_placed;
    placements.push_back(placement);

    if (requested_sram == 0) {
      break;
    }
  }

  if (requested_sram > 0) {
    return PlacementStatus::TooLarge;
  }

  return concretize_placements(pipeline, {table->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, placements);
}

PlacementResult find_placements_reg(const Pipeline &pipeline, const Register *reg, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(reg->id) && "Register already placed");

  if (reg->is_too_large()) {
    return PlacementStatus::TooLarge;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  // A register too large for one P4 register is emitted as several, its parts, each holding a
  // range of the index (split_registers_into_parts). Part by part, each goes in the first stage
  // from the soonest on with room for it: a register larger than one stage goes on in the
  // following ones, like a table, and its readers wait for
  // the last of them (get_soonest_stage_satisfying_all_dependencies). A stage holding parts
  // matches on the index once and gives the register's tables their logical ids once.
  const std::vector<bits_t> parts = reg->get_parts_sram();
  const bits_t xbar               = align_to_byte(reg->index_size);
  const int logical_ids           = reg->get_num_logical_ids();

  std::vector<Placement> placements;
  size_t next_part = 0;

  for (const Stage &stage : pipeline.resources->stages) {
    if (next_part == parts.size()) {
      break;
    }
    if (stage.stage_id < soonest_stage_id || xbar > stage.available_exact_match_xbar || logical_ids > stage.available_logical_ids) {
      continue;
    }

    Placement placement = {
        .stage_id      = stage.stage_id,
        .sram          = 0,
        .tcam          = 0,
        .map_ram       = 0,
        .xbar          = xbar,
        .logical_ids   = logical_ids,
        .stateful_alus = 0,
        .obj           = reg->id,
        .type          = reg->type,
    };
    while (next_part < parts.size()) {
      const bits_t sram = align_to_byte(parts[next_part]);
      if (placement.sram + sram > stage.available_sram || placement.map_ram + sram > stage.available_map_ram ||
          placement.stateful_alus + 1 > stage.available_stateful_alus) {
        break;
      }
      placement.sram += sram;
      placement.map_ram += sram;
      placement.stateful_alus++;
      next_part++;
    }

    if (placement.stateful_alus > 0) {
      placements.push_back(placement);
    }
  }

  if (next_part < parts.size()) {
    return PlacementStatus::TooLarge;
  }

  return concretize_placements(pipeline, {reg->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, placements);
}

PlacementResult find_placements_meter(const Pipeline &pipeline, const Meter *meter, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(meter->id) && "Meter already placed");

  if (static_cast<int>(meter->keys.size()) > pipeline.properties.max_exact_match_keys) {
    return PlacementStatus::TooManyKeys;
  }

  if (meter->get_match_xbar_consume() > pipeline.properties.exact_match_xbar_per_stage) {
    return PlacementStatus::XBarConsumptionExceedsLimit;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  bits_t requested_sram = align_to_byte(meter->get_consumed_sram());
  bits_t requested_xbar = align_to_byte(meter->get_match_xbar_consume());

  std::vector<Placement> placements;

  for (const Stage &stage : pipeline.resources->stages) {
    if (stage.stage_id < soonest_stage_id) {
      continue;
    }

    if (stage.available_sram == 0) {
      continue;
    }

    if (requested_xbar > stage.available_exact_match_xbar) {
      continue;
    }

    if (stage.available_logical_ids == 0) {
      continue;
    }

    if (stage.available_stateful_alus == 0) {
      continue;
    }

    // This is not actually how it happens, but this is a VERY simple placer.
    const bits_t amount_placed = std::min(requested_sram, stage.available_sram);

    const Placement placement = {
        .stage_id      = stage.stage_id,
        .sram          = amount_placed,
        .tcam          = 0,
        .map_ram       = 0,
        .xbar          = requested_xbar,
        .logical_ids   = 1,
        .stateful_alus = 1,
        .obj           = meter->id,
        .type          = meter->type,
    };

    requested_sram -= amount_placed;
    placements.push_back(placement);

    if (requested_sram == 0) {
      break;
    }
  }

  if (requested_sram > 0) {
    return PlacementStatus::TooLarge;
  }

  return concretize_placements(pipeline, {meter->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, placements);
}

PlacementResult find_placements_hash(const Pipeline &pipeline, const Hash *hash, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(hash->id) && "Hash already placed");

  if (static_cast<int>(hash->keys.size()) > pipeline.properties.max_exact_match_keys) {
    return PlacementStatus::TooManyKeys;
  }

  if (hash->get_match_xbar_consume() > pipeline.properties.exact_match_xbar_per_stage) {
    return PlacementStatus::XBarConsumptionExceedsLimit;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  const bits_t requested_xbar = align_to_byte(hash->get_match_xbar_consume());

  std::vector<Placement> placements;

  for (const Stage &stage : pipeline.resources->stages) {
    if (stage.stage_id < soonest_stage_id) {
      continue;
    }

    if (requested_xbar > stage.available_exact_match_xbar) {
      continue;
    }

    if (stage.available_logical_ids == 0) {
      continue;
    }

    const Placement placement = {
        .stage_id    = stage.stage_id,
        .sram        = 0,
        .tcam        = 0,
        .map_ram     = 0,
        .xbar        = requested_xbar,
        .logical_ids = 1,
        .obj         = hash->id,
        .type        = hash->type,
    };

    placements.push_back(placement);
    break;
  }

  if (placements.empty()) {
    return PlacementStatus::MultipleReasons;
  }

  return concretize_placements(pipeline, {hash->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, placements);
}

PlacementResult find_placements_compute_action(const Pipeline &pipeline, const ComputeAction *action, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(action->id) && "Compute action already placed");

  if (action->get_hash_bits() > ComputeAction::MAX_HASH_BITS_PER_ACTION) {
    return PlacementStatus::TooLarge;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  // A keyless table with a single default action: one logical ID, no match resources. Ops
  // through the hash unit take hash distribution units.
  const int hash_dist_units = action->get_hash_dist_units();

  std::vector<Placement> placements;

  for (const Stage &stage : pipeline.resources->stages) {
    if (stage.stage_id < soonest_stage_id) {
      continue;
    }

    if (stage.available_logical_ids == 0) {
      continue;
    }

    if (hash_dist_units > stage.available_hash_dist_units) {
      continue;
    }

    const Placement placement = {
        .stage_id        = stage.stage_id,
        .sram            = 0,
        .tcam            = 0,
        .map_ram         = 0,
        .xbar            = 0,
        .logical_ids     = 1,
        .hash_dist_units = hash_dist_units,
        .obj             = action->id,
        .type            = action->type,
    };

    placements.push_back(placement);
    break;
  }

  if (placements.empty()) {
    return PlacementStatus::NoAvailableStage;
  }

  return concretize_placements(pipeline, {action->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, placements);
}

PlacementResult find_placements_digest(const Pipeline &pipeline, const Digest *digest, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(digest->id) && "Digest already placed");

  if (pipeline.resources->used_digests >= pipeline.properties.max_digests) {
    return PlacementStatus::NotEnoughDigests;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  const Placement placement = {
      .stage_id    = soonest_stage_id,
      .sram        = 0,
      .tcam        = 0,
      .map_ram     = 0,
      .xbar        = 0,
      .logical_ids = 0,
      .obj         = digest->id,
      .type        = digest->type,
  };

  return concretize_placements(pipeline, {digest->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, {placement});
}

PlacementResult find_placements_lpm(const Pipeline &pipeline, const LPM *lpm, const std::unordered_set<DS_ID> &deps) {
  assert(!pipeline.already_placed(lpm->id) && "LPM already placed");

  if (lpm->get_match_xbar_consume() > pipeline.properties.exact_match_xbar_per_stage) {
    return PlacementStatus::XBarConsumptionExceedsLimit;
  }

  const int soonest_stage_id = pipeline.get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return PlacementStatus::UnmetDependencies;
  }

  bits_t requested_tcam = align_to_byte(lpm->get_consumed_tcam());
  bits_t requested_xbar = align_to_byte(lpm->get_match_xbar_consume());

  std::vector<Placement> placements;

  for (const Stage &stage : pipeline.resources->stages) {
    if (stage.stage_id < soonest_stage_id) {
      continue;
    }

    if (stage.available_tcam == 0) {
      continue;
    }

    if (requested_xbar > stage.available_exact_match_xbar) {
      continue;
    }

    if (stage.available_logical_ids == 0) {
      continue;
    }

    // This is not actually how it happens, but this is a VERY simple placer.
    const bits_t amount_placed = std::min(requested_tcam, stage.available_tcam);

    const Placement placement = {
        .stage_id    = stage.stage_id,
        .sram        = 0,
        .tcam        = amount_placed,
        .map_ram     = 0,
        .xbar        = requested_xbar,
        .logical_ids = 1,
        .obj         = lpm->id,
        .type        = lpm->type,
    };

    requested_tcam -= amount_placed;
    placements.push_back(placement);

    if (requested_tcam == 0) {
      break;
    }
  }

  if (requested_tcam > 0) {
    return PlacementStatus::TooLarge;
  }

  return concretize_placements(pipeline, {lpm->id, std::make_shared<const std::unordered_set<DS_ID>>(deps)}, placements);
}

} // namespace SimplePlacer
} // namespace Tofino
} // namespace LibSynapse