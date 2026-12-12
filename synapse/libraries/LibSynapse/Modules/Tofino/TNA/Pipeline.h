#pragma once

#include <LibSynapse/Modules/Tofino/DataStructures/DataStructures.h>
#include <LibSynapse/Modules/Tofino/TNA/TNAProperties.h>

#include <LibCore/Cow.h>
#include <LibCore/Types.h>

#include <cstdlib>
#include <unordered_set>
#include <vector>

namespace LibSynapse {
namespace Tofino {

enum class PlacementStatus {
  Success,
  TooLarge,
  TooManyKeys,
  XBarConsumptionExceedsLimit,
  NoAvailableStage,
  InconsistentPlacement,
  SelfDependence,
  NotEnoughDigests,
  UnmetDependencies,
  MultipleReasons,
  Unsat,
  Unknown,
};

inline std::ostream &operator<<(std::ostream &os, const PlacementStatus &status) {
  switch (status) {
  case PlacementStatus::Success:
    os << "Success";
    break;
  case PlacementStatus::TooLarge:
    os << "Too large";
    break;
  case PlacementStatus::TooManyKeys:
    os << "Too many keys";
    break;
  case PlacementStatus::XBarConsumptionExceedsLimit:
    os << "Xbar consumption exceeds limit";
    break;
  case PlacementStatus::NoAvailableStage:
    os << "No available stage";
    break;
  case PlacementStatus::InconsistentPlacement:
    os << "Inconsistent placement";
    break;
  case PlacementStatus::SelfDependence:
    os << "Self dependence";
    break;
  case PlacementStatus::NotEnoughDigests:
    os << "Not enough digests";
    break;
  case PlacementStatus::UnmetDependencies:
    os << "Unmet dependencies";
    break;
  case PlacementStatus::MultipleReasons:
    os << "Multiple reasons";
    break;
  case PlacementStatus::Unsat:
    os << "Unsat";
    break;
  case PlacementStatus::Unknown:
    os << "Unknown";
    break;
  }
  return os;
}

inline std::string placement_status_to_string(const PlacementStatus &status) {
  std::stringstream ss;
  ss << status;
  return ss.str();
}

// The template's first table: the ingress port to the NF's device, applied ahead of everything
// else in every program. Placed at stage 0 of the ingress when a context is created (see
// TofinoContext), so that a condition on the device is a stage after it (get_control_deps).
inline const DS_ID INGRESS_PORT_TO_NF_DEV_TABLE = "ingress_port_to_nf_dev";

// Which half of the chip a placement belongs to. Memory is shared between them -- one physical
// stage's SRAM, TCAM and logical IDs serve both -- but depth is not: the ingress runs to
// completion before the egress starts.
enum class Gress { Ingress, Egress };

inline const char *to_string(Gress gress) { return gress == Gress::Egress ? "egress" : "ingress"; }

struct Stage {
  int stage_id;
  bits_t available_sram;
  bits_t available_tcam;
  bits_t available_map_ram;
  bits_t available_exact_match_xbar;
  int available_logical_ids;
  int available_hash_dist_units;
  int available_stateful_alus;
  // A placement copies every stage and changes one or two: copies share the sets until then.
  LibCore::Cow<std::unordered_set<DS_ID>> data_structures;
};

struct PipelineResources {
  std::vector<Stage> stages;
  u8 used_digests;

  // Computations placed in each gress, for the whole program. Neither is ever reset: bf-p4c lays
  // a gress out as a whole, so what a recirculated packet computes on its later laps still has to
  // sit alongside the first lap's work, and the same holds for the egress across passes. Crossing
  // moves the charge to the other gress rather than clearing anything, so the two budgets
  // together are all a solution ever gets. (Two earlier attempts reset per pass and per crossing;
  // both modelled a constraint the hardware does not have.)
  int used_compute_ops_ingress;
  int used_compute_ops_egress;
  Gress gress;

  PipelineResources(const tna_properties_t &properties);
  PipelineResources(const PipelineResources &other);
  PipelineResources &operator=(const PipelineResources &other) = default;
};

// A dependency set is fixed once requested; requests share it across the many copies of a
// pipeline (one per speculation), so copying a pipeline costs O(requests), not O(requests^2).
struct PlacementRequest {
  DS_ID ds;
  std::shared_ptr<const std::unordered_set<DS_ID>> deps;
  // Which gress placed this. The stages themselves stay shared -- one physical stage's SRAM, TCAM
  // and logical IDs serve both gresses, so summing them there is right -- but *depth* is not
  // shared: the ingress runs to completion before the egress starts, so an egress table need not
  // sit after the ingress tables it reads from.
  Gress gress = Gress::Ingress;
};

struct PlacementResult {
  PlacementStatus status;
  std::optional<PipelineResources> resources;

  PlacementResult();
  PlacementResult(PlacementStatus _status);
  PlacementResult(const PipelineResources &_resources);
};

struct Pipeline {
  const tna_properties_t &properties;
  const DataStructures &data_structures;

  // Both change only when something is placed, and a pipeline is copied far more often than
  // that (once per speculation): copies share them until then.
  LibCore::Cow<PipelineResources> resources;
  LibCore::Cow<std::vector<PlacementRequest>> placement_requests;

  Pipeline(const tna_properties_t &_properties, const DataStructures &_data_structures);
  Pipeline(const Pipeline &other, const DataStructures &_data_structures);

  u8 get_used_stages() const {
    return std::count_if(resources->stages.begin(), resources->stages.end(), [](const Stage &stage) { return !stage.data_structures->empty(); });
  }

  bits_t get_memory_usage() const {
    bits_t used_memory = 0;
    for (const Stage &stage : resources->stages) {
      used_memory += properties.sram_per_stage - stage.available_sram;
      used_memory += properties.tcam_per_stage - stage.available_tcam;
      used_memory += properties.map_ram_per_stage - stage.available_map_ram;
    }
    return used_memory;
  }

  u8 get_used_digests() const { return resources->used_digests; }

  int get_used_compute_ops() const {
    return resources->gress == Gress::Egress ? resources->used_compute_ops_egress : resources->used_compute_ops_ingress;
  }
  bool compute_op_fits() const { return get_used_compute_ops() < properties.max_compute_ops_per_gress; }
  void charge_compute_op() {
    PipelineResources &r = resources.mutate();
    (r.gress == Gress::Egress ? r.used_compute_ops_egress : r.used_compute_ops_ingress)++;
  }
  void cross_to_egress() { resources.mutate().gress = Gress::Egress; }
  void set_gress(Gress gress) {
    if (resources->gress != gress) {
      resources.mutate().gress = gress;
    }
  }
  // A recirculated packet re-enters through the ingress, so later laps are charged there again.
  void back_to_ingress() { resources.mutate().gress = Gress::Ingress; }
  Gress get_gress() const { return resources->gress; }

  bool detect_changes_to_already_placed_data_structure(const DS *ds, const std::unordered_set<DS_ID> &deps) const;
  std::unordered_set<DS_ID> new_dependencies(const DS *ds, const std::unordered_set<DS_ID> &deps) const;
  // The pipeline's requests with `ds` waiting for `deps` as well; empty when it already sits after them.
  std::vector<PlacementRequest> requests_delaying(const DS *ds, const std::unordered_set<DS_ID> &deps) const;
  PlacementStatus can_reach_again(const DS *ds, const std::unordered_set<DS_ID> &deps) const;
  int get_soonest_stage_satisfying_all_dependencies(const std::unordered_set<DS_ID> &deps) const;

  int get_placed_stage(DS_ID ds_id) const;
  // The gress that requested `ds_id`'s placement, if any did.
  std::optional<Gress> get_placed_gress(DS_ID ds_id) const {
    for (const PlacementRequest &request : *placement_requests) {
      if (request.ds == ds_id) {
        return request.gress;
      }
    }
    return std::nullopt;
  }
  bool already_requested(DS_ID ds_id) const;
  bool already_placed(DS_ID ds_id) const;

  void place(const DS *ds, const std::unordered_set<DS_ID> &deps);
  // A placed compute action another path now reaches later than it sits: its dependencies grow
  // by `extra_deps` and the layout is redone, so it moves down and what depends on it follows
  // (the emitter hoists a shared run to the join after its arms, and bf-p4c lays it out after
  // both). Why not, and nothing changed, when the pipeline no longer fits.
  PlacementStatus delay(DS_ID action, const std::unordered_set<DS_ID> &extra_deps);
  // The stage a new compute action would take under the simple placer's rules, or -1.
  int find_stage_for_compute_action(const ComputeAction *action, const std::unordered_set<DS_ID> &deps) const;
  // An op appended to a placed compute action: charges its extra hash-distribution units in
  // the action's stage and extends the request's dependencies (for later re-placements).
  void append_to_compute_action(DS_ID action_id, int extra_hash_dist_units, const std::unordered_set<DS_ID> &extra_deps);
  PlacementStatus can_place(const DS *ds, const std::unordered_set<DS_ID> &deps) const;
  // For a walk's decline reason: where `deps` sit, the soonest stage after them, and what each
  // stage has left of what a compute action consumes (a logical id, hash-distribution units).
  std::string describe_compute_capacity(const std::unordered_set<DS_ID> &deps) const;
  // Simple placer only (no ILP fallback): cheap and conservative, for speculation.
  PlacementStatus can_place_fast(const DS *ds, const std::unordered_set<DS_ID> &deps) const;
  PlacementResult find_placements(const DS *ds, const std::unordered_set<DS_ID> &deps) const;

  void debug() const;
  void dump(std::ostream &os) const;
  // One line per placement request, in request order: its data structure, stage, gress and
  // dependencies (each with its own stage). What the model believes about a program's layout,
  // to line up against bf-p4c's table dependency summary.
  void dump_placements(std::ostream &os) const;
};

} // namespace Tofino
} // namespace LibSynapse