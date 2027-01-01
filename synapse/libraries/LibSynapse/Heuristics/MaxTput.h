#pragma once

#include <LibSynapse/Heuristics/Heuristic.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>

#include <algorithm>
#include <deque>
#include <optional>
#include <unordered_map>
#include <vector>

namespace LibSynapse {

using LibBDD::bdd_node_id_t;

class MaxTput : public HeuristicCfg {
private:
  struct decision_hasher_t {
    std::size_t operator()(const decision_t &decision) const {
      size_t hash = 0;

      hash ^= std::hash<bdd_node_id_t>{}(decision.node);
      hash ^= std::hash<ModuleType>{}(decision.module);

      for (const auto &[key, value] : decision.params) {
        hash ^= std::hash<std::string>{}(key);
        hash ^= std::hash<i32>{}(value);
      }

      return hash;
    }
  };

  std::unordered_map<decision_t, i64, decision_hasher_t> decisions_perf;

  struct correction_t {
    std::deque<i64> latest_observed_scores;
    i64 target         = 0;
    u32 mispredictions = 0;
  };

  std::unordered_map<bdd_node_id_t, correction_t> corrections;
  u64 corrections_version;

  struct corrected_score_t {
    u64 corrections_version;
    i64 score;
  };

  mutable std::unordered_map<ep_id_t, corrected_score_t> corrected_scores;

public:
  MaxTput()
      : HeuristicCfg("MaxTput",
                     {
                         BUILD_METRIC(MaxTput, get_tput_speculation, Objective::Max),
                         BUILD_METRIC(MaxTput, get_bdd_progress, Objective::Max),
                         BUILD_METRIC(MaxTput, get_pipeline_usage, Objective::Min),
                         BUILD_METRIC(MaxTput, get_memory_usage, Objective::Min),
                         BUILD_METRIC(MaxTput, get_recirculations, Objective::Min),
                     }),
        corrections_version(0) {}

  MaxTput &operator=(const MaxTput &other) {
    assert(other.name == name && "Mismatched names");
    assert(other.metrics.size() == metrics.size() && "Mismatched metrics");
    decisions_perf      = other.decisions_perf;
    corrections         = other.corrections;
    corrections_version = other.corrections_version;
    corrected_scores    = other.corrected_scores;
    return *this;
  }

  // virtual bool mutates(const impl_t &impl) const override {
  //   const EP *old_ep = impl.decision.ep;
  //   const EP *new_ep = impl.result;

  //   assert(new_ep);

  //   // Just an edge case for the first step on the search space.
  //   if (!old_ep) {
  //     return false;
  //   }

  //   pps_t old_spec = old_ep->speculate_tput_pps();
  //   pps_t new_spec = new_ep->speculate_tput_pps();

  //   return new_spec < old_spec;
  // }

  std::optional<misprediction_t> correct_speculation(const EP *plan, const LibBDD::BDDNode *node, const std::vector<const EP *> &new_plans) override {
    if (mispredictions_to_correct == 0 || new_plans.empty()) {
      return {};
    }

    const i64 speculated = get_ranked_tput_speculation(plan);
    i64 observed         = 0;
    for (const EP *new_plan : new_plans) {
      observed = std::max(observed, get_ranked_tput_speculation(new_plan));
    }
    if (observed >= speculated) {
      return {};
    }

    correction_t &correction = corrections[node->get_id()];
    const bool was_complete  = correction.mispredictions >= mispredictions_to_correct;
    const i64 old_target     = correction.target;

    correction.latest_observed_scores.push_back(observed);
    if (correction.latest_observed_scores.size() > mispredictions_to_correct) {
      correction.latest_observed_scores.pop_front();
    }
    correction.target = *std::max_element(correction.latest_observed_scores.begin(), correction.latest_observed_scores.end());
    correction.mispredictions++;

    const bool changes_scores = !was_complete || correction.target != old_target;
    if (changes_scores) {
      corrections_version++;
    }
    return misprediction_t{node->get_id(), speculated, observed, correction.target, correction.mispredictions, changes_scores};
  }

  virtual std::vector<heuristic_metadata_t> get_metadata(const EP *ep) const override {
    return {
        build_meta_tput_estimate(ep),
        build_meta_tput_speculation(ep),
        heuristic_metadata_t{
            .name        = "Recirculations",
            .description = std::to_string(get_recirculations(ep)),
        },
        heuristic_metadata_t{
            .name        = "BDD Progress",
            .description = std::to_string(get_bdd_progress(ep)) + " / " + std::to_string(ep->get_bdd()->size()),
        },
        heuristic_metadata_t{
            .name        = "Stages",
            .description = std::to_string(get_pipeline_usage(ep)),
        },
        heuristic_metadata_t{
            .name        = "Memory Usage",
            .description = std::to_string(get_memory_usage(ep)) + " bits",
        },
    };
  }

private:
  i64 get_bdd_progress(const EP *ep) const {
    const EPMeta &meta = ep->get_meta();
    return meta.processed_nodes.size();
  }

  // Ranked at 3 significant digits: the estimate is not accurate beyond that, and comparing it
  // exactly made the search chase rounding noise (a speculated vs a placed recirculation differ
  // by ~1000 pps) back to every open sibling.
  i64 get_ranked_tput_speculation(const EP *ep) const {
    i64 tput = ep->speculate_tput_pps();
    i64 unit = 1;
    while (tput / unit >= 1000) {
      unit *= 10;
    }
    return (tput / unit) * unit;
  }

  i64 get_tput_speculation(const EP *ep) const {
    const i64 speculated = get_ranked_tput_speculation(ep);
    if (corrections.empty()) {
      return speculated;
    }

    const auto cached = corrected_scores.find(ep->get_id());
    if (cached != corrected_scores.end() && cached->second.corrections_version == corrections_version) {
      return cached->second.score;
    }

    std::vector<const correction_t *> ahead;
    const bdd_node_ids_t &done_nodes = ep->get_meta().processed_nodes;
    for (const auto &[node, correction] : corrections) {
      if (correction.target < speculated && !done_nodes.contains(node) && ep->get_bdd()->get_node_by_id(node)) {
        ahead.push_back(&correction);
      }
    }
    std::sort(ahead.begin(), ahead.end(), [](const correction_t *a, const correction_t *b) {
      return a->target != b->target ? a->target > b->target : a->mispredictions > b->mispredictions;
    });

    i64 corrected = speculated;
    for (const correction_t *correction : ahead) {
      if (correction->target >= corrected) {
        continue;
      }
      const i64 steps = std::min(correction->mispredictions, mispredictions_to_correct);
      corrected -= (corrected - correction->target) * steps / mispredictions_to_correct;
    }

    corrected_scores[ep->get_id()] = {corrections_version, corrected};
    return corrected;
  }

  i64 get_pipeline_usage(const EP *ep) const {
    const Tofino::TNA &tna = ep->get_ctx().get_target_ctx<Tofino::TofinoContext>()->get_tna();
    return tna.pipeline.get_used_stages();
  }

  i64 get_memory_usage(const EP *ep) const {
    const Tofino::TNA &tna = ep->get_ctx().get_target_ctx<Tofino::TofinoContext>()->get_tna();
    return tna.pipeline.get_memory_usage();
  }

  i64 get_recirculations(const EP *ep) const {
    i64 recirculations = 0;

    auto found_it = ep->get_meta().modules_counter.find(ModuleType::Tofino_Recirculate);
    if (found_it != ep->get_meta().modules_counter.end()) {
      recirculations += found_it->second;
    }
    for (const spec_impl_lite_t &spec : ep->get_speculations().speculations_per_node) {
      if (spec.recirculated) {
        recirculations++;
      }
    }

    return recirculations;
  }
};

} // namespace LibSynapse