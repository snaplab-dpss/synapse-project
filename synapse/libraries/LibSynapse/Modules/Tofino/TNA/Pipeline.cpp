#include <LibSynapse/Modules/Tofino/TNA/Pipeline.h>
#include <LibSynapse/Modules/Tofino/TNA/SimplePlacer.h>
#include <LibSynapse/Modules/Tofino/TNA/SolverPlacer.h>
#include <LibSynapse/SpeculationScope.h>
#include <LibSynapse/Walk.h>

#include <LibCore/Debug.h>

#include <algorithm>
#include <iostream>
#include <vector>

namespace LibSynapse {
namespace Tofino {

using LibCore::int2hr;

PlacementResult::PlacementResult() : status(PlacementStatus::Unknown) {}

PlacementResult::PlacementResult(PlacementStatus _status) : status(_status) {
  assert(status != PlacementStatus::Success && "PlacementResult should not be created with Success status");
}

PlacementResult::PlacementResult(const PipelineResources &_resources) : status(PlacementStatus::Success), resources(_resources) {}

PipelineResources::PipelineResources(const tna_properties_t &properties) {
  used_digests = 0;
  gress        = Gress::Ingress;
  for (int stage_id = 0; stage_id < properties.stages; stage_id++) {
    const Stage s{
        .stage_id                   = stage_id,
        .available_sram             = properties.sram_per_stage,
        .available_tcam             = properties.tcam_per_stage,
        .available_map_ram          = properties.map_ram_per_stage,
        .available_exact_match_xbar = properties.exact_match_xbar_per_stage,
        .available_logical_ids      = properties.max_logical_sram_and_tcam_tables_per_stage,
        .available_hash_dist_units  = properties.hash_dist_units_per_stage,
        .available_stateful_alus    = properties.stateful_alus_per_stage,
        .data_structures            = {},
    };

    stages.push_back(s);
  }
}

PipelineResources::PipelineResources(const PipelineResources &other) : stages(other.stages), used_digests(other.used_digests), gress(other.gress) {}

Pipeline::Pipeline(const tna_properties_t &_properties, const DataStructures &_data_structures)
    : properties(_properties), data_structures(_data_structures), resources(_properties) {}

Pipeline::Pipeline(const Pipeline &other, const DataStructures &_data_structures)
    : properties(other.properties), data_structures(_data_structures), resources(other.resources), placement_requests(other.placement_requests) {}

void Pipeline::dump(std::ostream &os) const {
  std::stringstream ss;
  ss << "\n";
  ss << "====================== TNA Pipeline ======================\n";

  for (const Stage &stage : resources->stages) {
    if (stage.data_structures->empty()) {
      continue;
    }

    const double sram_usage    = 100.0 - (stage.available_sram * 100.0) / properties.sram_per_stage;
    const bits_t sram_consumed = properties.sram_per_stage - stage.available_sram;

    const double tcam_usage    = 100.0 - (stage.available_tcam * 100.0) / properties.tcam_per_stage;
    const bits_t tcam_consumed = properties.tcam_per_stage - stage.available_tcam;

    const double map_ram_usage    = 100.0 - (stage.available_map_ram * 100.0) / properties.map_ram_per_stage;
    const bits_t map_ram_consumed = properties.map_ram_per_stage - stage.available_map_ram;

    const double xbar_usage    = 100.0 - (stage.available_exact_match_xbar * 100.0) / properties.exact_match_xbar_per_stage;
    const bits_t xbar_consumed = properties.exact_match_xbar_per_stage - stage.available_exact_match_xbar;

    ss << "-------------------------------------\n";
    ss << "Stage " << stage.stage_id;
    ss << "\n";

    ss << "SRAM: ";
    ss << int2hr(sram_consumed / 8);
    ss << "/";
    ss << int2hr(properties.sram_per_stage / 8);
    ss << " B ";
    ss << "(" << sram_usage << "%)";
    ss << "\n";

    ss << "TCAM: ";
    ss << int2hr(tcam_consumed / 8);
    ss << "/";
    ss << int2hr(properties.tcam_per_stage / 8);
    ss << " B ";
    ss << "(" << tcam_usage << "%)";
    ss << "\n";

    ss << "MapRAM: ";
    ss << int2hr(map_ram_consumed / 8);
    ss << "/";
    ss << int2hr(properties.map_ram_per_stage / 8);
    ss << " B ";
    ss << "(" << map_ram_usage << "%)";
    ss << "\n";

    ss << "Logical IDs: " << (properties.max_logical_sram_and_tcam_tables_per_stage - stage.available_logical_ids) << "/"
       << properties.max_logical_sram_and_tcam_tables_per_stage << "\n";
    ss << "Hash Dist Units: " << (properties.hash_dist_units_per_stage - stage.available_hash_dist_units) << "/"
       << properties.hash_dist_units_per_stage << "\n";
    ss << "Stateful ALUs: " << (properties.stateful_alus_per_stage - stage.available_stateful_alus) << "/" << properties.stateful_alus_per_stage
       << "\n";

    ss << "Exact Match Crossbar: ";
    ss << int2hr(xbar_consumed / 8);
    ss << "/";
    ss << int2hr(properties.exact_match_xbar_per_stage / 8);
    ss << " B ";
    ss << "(" << xbar_usage << "%)";
    ss << "\n";

    std::vector<DS_ID> sorted_ds_ids(stage.data_structures->begin(), stage.data_structures->end());
    std::sort(sorted_ds_ids.begin(), sorted_ds_ids.end());

    ss << "Objs: [";
    bool first = true;
    for (const DS_ID &ds_id : sorted_ds_ids) {
      if (!first) {
        ss << ",";
      }
      ss << ds_id;
      first = false;
    }
    ss << "]";
    ss << "\n";

    ss << "-------------------------------------\n";
  }

  ss << "==========================================================\n";

  os << ss.str();
}

void Pipeline::debug() const { dump(std::cerr); }

void Pipeline::dump_placements(std::ostream &os) const {
  for (const PlacementRequest &request : *placement_requests) {
    os << "[placed] " << request.ds << " stage=" << get_placed_stage(request.ds) << " gress=" << to_string(request.gress) << " deps:";
    for (const DS_ID &dep : *request.deps) {
      os << " " << dep << "@" << get_placed_stage(dep);
    }
    os << "\n";
  }
}

int Pipeline::get_placed_stage(DS_ID ds_id) const {
  auto it = std::find_if(resources->stages.begin(), resources->stages.end(),
                         [ds_id](const Stage &stage) { return stage.data_structures->contains(ds_id); });

  if (it != resources->stages.end()) {
    return it->stage_id;
  }

  return -1;
}

int Pipeline::get_last_placed_stage(DS_ID ds_id) const {
  int last_stage_id = -1;
  for (const Stage &stage : resources->stages) {
    if (stage.data_structures->contains(ds_id)) {
      last_stage_id = stage.stage_id;
    }
  }
  return last_stage_id;
}

bool Pipeline::already_placed(DS_ID ds_id) const { return get_placed_stage(ds_id) >= 0; }

bool Pipeline::already_requested(DS_ID ds_id) const {
  return std::any_of(placement_requests->begin(), placement_requests->end(),
                     [ds_id](const PlacementRequest &request) { return request.ds == ds_id; });
}

bool Pipeline::detect_changes_to_already_placed_data_structure(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  const std::vector<std::unordered_set<const DS *>> internal_primitive = ds->get_internal_primitive();

  if (!already_requested(ds->id)) {
    return false;
  }

  bool change = false;
  for (const std::unordered_set<const DS *> &independent_data_structures : internal_primitive) {
    for (const DS *independent_ds : independent_data_structures) {
      if (!already_placed(independent_ds->id)) {
        change = true;
        break;
      }
    }
  }

  return change;
}

// The dependencies a structure that is placed already meets with again, where the program
// reaches it from another place, less the ones it is already known to wait for and itself.
std::unordered_set<DS_ID> Pipeline::new_dependencies(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  const auto request_it =
      std::find_if(placement_requests->begin(), placement_requests->end(), [ds](const PlacementRequest &request) { return request.ds == ds->id; });
  assert(request_it != placement_requests->end() && "Not placed yet");

  std::unordered_set<DS_ID> own{ds->id};
  for (const std::unordered_set<const DS *> &primitives : ds->get_internal_primitive()) {
    for (const DS *primitive : primitives) {
      own.insert(primitive->id);
    }
  }

  std::unordered_set<DS_ID> fresh;
  for (const DS_ID &dep : deps) {
    if (!own.contains(dep) && !request_it->deps->contains(dep)) {
      fresh.insert(dep);
    }
  }
  return fresh;
}

// A structure is in one place of the pipeline however many places of the program use it, so it
// has to come after what each of them waits for. Reached again with dependencies that end at or
// after its stage, it is placed again, later, and what depends on it follows. When that cannot be
// done the plan has to reach it some other way, in another pass.
std::vector<PlacementRequest> Pipeline::requests_delaying(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  // An action shared by several paths is moved by the code that shares it (Pipeline::delay).
  if (ds->type == DSType::ComputeAction) {
    return {};
  }

  // A speculation asks from where the plan stands now about a node far ahead: what that node will
  // wait for is not known yet. The question is settled when the node is reached.
  if (SpeculationScope::active()) {
    return {};
  }

  const std::unordered_set<DS_ID> fresh = new_dependencies(ds, deps);
  if (fresh.empty()) {
    return std::vector<PlacementRequest>{};
  }

  int first_stage = -1;
  for (const std::unordered_set<const DS *> &primitives : ds->get_internal_primitive()) {
    for (const DS *primitive : primitives) {
      const int stage = get_placed_stage(primitive->id);
      first_stage     = first_stage < 0 ? stage : std::min(first_stage, stage);
    }
  }
  const int soonest_stage = get_soonest_stage_satisfying_all_dependencies(fresh);
  if (soonest_stage >= 0 && soonest_stage <= first_stage) {
    return std::vector<PlacementRequest>{};
  }

  std::vector<PlacementRequest> requests = *placement_requests;
  for (PlacementRequest &request : requests) {
    if (request.ds == ds->id) {
      std::unordered_set<DS_ID> all = *request.deps;
      all.insert(fresh.begin(), fresh.end());
      request.deps = std::make_shared<const std::unordered_set<DS_ID>>(all);
    }
  }
  return requests;
}

PlacementStatus Pipeline::can_reach_again(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  const std::vector<PlacementRequest> requests = requests_delaying(ds, deps);
  if (requests.empty()) {
    return PlacementStatus::Success;
  }
  return SimplePlacer::replay_requests(*this, requests).status;
}

int Pipeline::get_soonest_stage_satisfying_all_dependencies(const std::unordered_set<DS_ID> &deps) const {
  if (deps.empty()) {
    return 0;
  }

  // A dependency placed in the other gress does not hold this one back. The ingress runs to
  // completion before the egress starts, and a later lap's ingress runs after the previous lap's
  // egress, so in either direction the value is already there and stage numbering starts afresh.
  // Without this an egress table had to sit after every ingress table it read, which on a full
  // ingress means past stage 20 -- no stage at all. That is why a plan died on the node right
  // after any crossing, and why a solution could only ever cross once, late.
  //
  // The stages themselves stay shared: one physical stage's memory serves both gresses.
  std::unordered_set<DS_ID> cummulative_ds;
  for (const PlacementRequest &request : *placement_requests) {
    if (request.gress != resources->gress) {
      cummulative_ds.insert(request.ds);
    }
  }

  if (std::all_of(deps.begin(), deps.end(), [&cummulative_ds](DS_ID dep) { return cummulative_ds.contains(dep); })) {
    return 0;
  }

  // After the last stage any dependency of this gress occupies: a table too large for one stage
  // goes on in the following ones, and its result is there only once the last of them has matched.
  // A stage also holds the other gress's structures, which are done by then whatever their stage.
  std::unordered_set<DS_ID> own_gress_deps;
  for (const DS_ID &dep : deps) {
    if (!cummulative_ds.contains(dep)) {
      own_gress_deps.insert(dep);
    }
  }

  int soonest_stage_id = -1;

  for (const Stage &stage : resources->stages) {
    cummulative_ds.insert(stage.data_structures->begin(), stage.data_structures->end());

    if (std::any_of(own_gress_deps.begin(), own_gress_deps.end(), [&stage](DS_ID dep) { return stage.data_structures->contains(dep); })) {
      soonest_stage_id = stage.stage_id + 1;
    }
  }

  const bool all_dependencies_are_satisfied =
      std::all_of(deps.begin(), deps.end(), [&cummulative_ds](DS_ID dep) { return cummulative_ds.find(dep) != cummulative_ds.end(); });
  if (!all_dependencies_are_satisfied) {
    soonest_stage_id = -1;
  }

  if (soonest_stage_id >= static_cast<int>(resources->stages.size())) {
    soonest_stage_id = -1;
  }

  return soonest_stage_id;
}

void Pipeline::place(const DS *ds, const std::unordered_set<DS_ID> &deps) {
  const bool duplicated_request = already_requested(ds->id);
  if (duplicated_request && !detect_changes_to_already_placed_data_structure(ds, deps)) {
    const std::vector<PlacementRequest> requests = requests_delaying(ds, deps);
    if (!requests.empty()) {
      const PlacementResult result = SimplePlacer::replay_requests(*this, requests);
      // The caller asked can_place() from the plan it had; the plan it places into may hold more
      // (its own module's steps). Where the two disagree the structure stays where it is.
      if (result.status != PlacementStatus::Success) {
        return;
      }
      resources.set(*result.resources);
      placement_requests.set(requests);
    }
    return;
  }

  std::unordered_map<DS_ID, int> stages_before;
  for (const DS_ID &part : ds->unwrap()) {
    stages_before[part] = get_placed_stage(part);
  }

  const PlacementResult result = find_placements(ds, deps);
  if (result.status != PlacementStatus::Success) {
    debug();
    panic("Cannot place data structure %s: %s", ds->id.c_str(), placement_status_to_string(result.status).c_str());
  }

  assert_or_panic(result.resources.has_value(), "Placement result should have resources on success");
  resources.set(*result.resources);

  if (ds->primitive) {
    if (!duplicated_request) {
      placement_requests.mutate().push_back({ds->id, std::make_shared<const std::unordered_set<DS_ID>>(deps), resources->gress});
    }
    return;
  }

  std::unordered_set<DS_ID> placed_now;
  bool others_stayed = true;
  for (const auto &[part, stage] : stages_before) {
    if (stage < 0) {
      placed_now.insert(part);
    } else if (get_placed_stage(part) != stage) {
      others_stayed = false;
    }
  }
  if (!duplicated_request || others_stayed) {
    if (!placed_now.empty()) {
      placement_requests.mutate().push_back({ds->id, std::make_shared<const std::unordered_set<DS_ID>>(deps), resources->gress,
                                             std::make_shared<const std::unordered_set<DS_ID>>(placed_now)});
    }
    return;
  }

  placement_requests.set(SimplePlacer::merge_requests_of(ds->id, *placement_requests, deps));
}

PlacementStatus Pipeline::delay(DS_ID action, const std::unordered_set<DS_ID> &extra_deps) {
  std::vector<PlacementRequest> requests = *placement_requests;
  auto request_it = std::find_if(requests.begin(), requests.end(), [&action](const PlacementRequest &request) { return request.ds == action; });
  assert_or_panic(request_it != requests.end(), "Compute action %s is not placed", action.c_str());
  if (std::all_of(extra_deps.begin(), extra_deps.end(), [&request_it](const DS_ID &dep) { return request_it->deps->contains(dep); })) {
    return PlacementStatus::Success;
  }
  std::unordered_set<DS_ID> deps = *request_it->deps;
  deps.insert(extra_deps.begin(), extra_deps.end());
  request_it->deps = std::make_shared<const std::unordered_set<DS_ID>>(deps);

  const PlacementResult result = SimplePlacer::replay_requests(*this, requests);
  if (result.status != PlacementStatus::Success) {
    return result.status;
  }
  resources.set(*result.resources);
  placement_requests.set(requests);
  return PlacementStatus::Success;
}

int Pipeline::find_stage_for_compute_action(const ComputeAction *action, const std::unordered_set<DS_ID> &deps) const {
  const int soonest_stage_id = get_soonest_stage_satisfying_all_dependencies(deps);
  if (soonest_stage_id < 0) {
    return -1;
  }
  const int hash_dist_units = action->get_hash_dist_units();
  for (const Stage &stage : resources->stages) {
    if (stage.stage_id >= soonest_stage_id && stage.available_logical_ids > 0 && stage.available_hash_dist_units >= hash_dist_units) {
      return stage.stage_id;
    }
  }
  return -1;
}

std::string Pipeline::describe_compute_capacity(const std::unordered_set<DS_ID> &deps) const {
  std::stringstream ss;
  ss << "in the " << to_string(resources->gress) << "; deps:";
  if (deps.empty()) {
    ss << " none";
  }
  for (const DS_ID &dep : deps) {
    ss << " " << dep << "@" << get_placed_stage(dep);
    for (const PlacementRequest &request : *placement_requests) {
      if (request.ds == dep) {
        ss << "/" << to_string(request.gress);
        break;
      }
    }
  }
  ss << "; soonest stage " << get_soonest_stage_satisfying_all_dependencies(deps);
  ss << "; free logical ids by stage:";
  for (const Stage &stage : resources->stages) {
    ss << " " << stage.available_logical_ids;
  }
  ss << "; free hash-dist units by stage:";
  for (const Stage &stage : resources->stages) {
    ss << " " << stage.available_hash_dist_units;
  }
  return ss.str();
}

void Pipeline::append_to_compute_action(DS_ID action_id, int extra_hash_dist_units, const std::unordered_set<DS_ID> &extra_deps) {
  const int stage_id = get_placed_stage(action_id);
  assert_or_panic(stage_id >= 0, "Compute action %s is not placed", action_id.c_str());

  if (extra_hash_dist_units > 0) {
    Stage &stage = resources.mutate().stages[stage_id];
    assert_or_panic(stage.available_hash_dist_units >= extra_hash_dist_units, "Not enough hash distribution units in stage %d", stage_id);
    stage.available_hash_dist_units -= extra_hash_dist_units;
  }

  for (PlacementRequest &request : placement_requests.mutate()) {
    if (request.ds != action_id) {
      continue;
    }
    if (std::all_of(extra_deps.begin(), extra_deps.end(), [&request](DS_ID dep) { return request.deps->contains(dep); })) {
      return;
    }
    std::unordered_set<DS_ID> deps = *request.deps;
    deps.insert(extra_deps.begin(), extra_deps.end());
    request.deps = std::make_shared<const std::unordered_set<DS_ID>>(deps);
    return;
  }
}

PlacementStatus Pipeline::can_place(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  if (ds->primitive) {
    if (deps.find(ds->id) != deps.end()) {
      return PlacementStatus::SelfDependence;
    }
  }

  if (is_placed_in_other_gress(ds)) {
    return PlacementStatus::InconsistentPlacement;
  }

  if (already_requested(ds->id) && !detect_changes_to_already_placed_data_structure(ds, deps)) {
    return can_reach_again(ds, deps);
  }

  return find_placements(ds, deps).status;
}

bool Pipeline::is_placed_in_other_gress(const DS *ds) const {
  const std::optional<Gress> gress = get_placed_gress(ds->id);
  if (!gress || *gress == get_gress()) {
    return false;
  }
  if (ds->primitive) {
    return ds->type == DSType::Register;
  }
  for (const std::unordered_set<const DS *> &level : ds->get_internal_primitive()) {
    if (std::any_of(level.begin(), level.end(), [](const DS *part) { return part->type == DSType::Register; })) {
      return true;
    }
  }
  return false;
}

PlacementStatus Pipeline::can_place_fast(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  if (ds->primitive) {
    if (deps.find(ds->id) != deps.end()) {
      return PlacementStatus::SelfDependence;
    }
  }

  if (is_placed_in_other_gress(ds)) {
    return PlacementStatus::InconsistentPlacement;
  }

  if (already_requested(ds->id) && !detect_changes_to_already_placed_data_structure(ds, deps)) {
    return can_reach_again(ds, deps);
  }

  return SimplePlacer::find_placements(*this, ds, deps).status;
}

PlacementResult Pipeline::find_placements(const DS *ds, const std::unordered_set<DS_ID> &deps) const {
  PlacementResult result;

  result = SimplePlacer::find_placements(*this, ds, deps);
  if (result.status == PlacementStatus::Success) {
    return result;
  }

  if (Walk::enabled()) {
    std::cerr << "[solver] the simple placer could not place " << ds->id << " (" << result.status << "); asking the solver\n";
  }

  // debug();
  // std::cerr << "Simple placer failed to place data structure: " << ds->id << "\n";
  // std::cerr << "Deps: [";
  // for (const DS_ID &dep : deps) {
  //   std::cerr << dep << ", ";
  // }
  // std::cerr << "]\n";
  // std::cerr << "Reason: " << placement_status_to_string(result.status) << "\n";

  return SolverPlacer::find_placements(*this, ds, deps);
}

} // namespace Tofino
} // namespace LibSynapse