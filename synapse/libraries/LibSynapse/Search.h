#pragma once

#include <LibSynapse/ExecutionPlan.h>
#include <LibSynapse/SearchSpace.h>
#include <LibSynapse/Heuristics/Heuristics.h>
#include <LibSynapse/Heuristics/Score.h>
#include <LibSynapse/Profiler.h>
#include <LibBDD/BDD.h>
#include <LibCore/Types.h>

#include <memory>
#include <vector>
#include <unordered_set>

namespace LibSynapse {

struct search_meta_t {
  size_t ss_size;
  time_t elapsed_time;
  u64 steps;
  u64 backtracks;
  u64 tput_speculation_mispredictions;
  std::unordered_map<bdd_node_id_t, int> visits_per_node;
  std::unordered_map<bdd_node_id_t, double> avg_children_per_node;
  u64 avg_bdd_size;
  double branching_factor;
  u32 log10_design_space;
  int unfinished_eps;
  int finished_eps;

  search_meta_t()
      : ss_size(0), elapsed_time(0), steps(0), backtracks(0), tput_speculation_mispredictions(0), avg_bdd_size(0), branching_factor(0),
        log10_design_space(0), unfinished_eps(0), finished_eps(0) {}

  search_meta_t(const search_meta_t &other) = default;
  search_meta_t(search_meta_t &&other)      = default;
};

struct search_report_t {
  std::string heuristic;
  std::unique_ptr<const EP> ep;
  std::unique_ptr<SearchSpace> search_space;
  Score score;
  std::vector<heuristic_metadata_t> heuristic_meta;
  search_meta_t meta;
  pps_t tput_estimation_pps;
  bps_t tput_estimation_bps;
};

inline constexpr u32 DEFAULT_MISPREDICTIONS_TO_CORRECT = 10;

struct search_config_t {
  bool no_reorder;
  std::vector<ep_id_t> peek;
  std::vector<ep_id_t> forced_search_decisions;
  bool pause_and_show_on_backtrack;
  bool not_greedy;
  bool allow_deadends;
  u32 mispredictions_to_correct;
  bool assert_integrity;
  std::string walk_file;
  bool walk_interactive;

  search_config_t()
      : no_reorder(false), pause_and_show_on_backtrack(false), not_greedy(false), allow_deadends(false),
        mispredictions_to_correct(DEFAULT_MISPREDICTIONS_TO_CORRECT), assert_integrity(false), walk_interactive(false) {}
};

class SearchEngine {
private:
  const targets_config_t &targets_config;
  const search_config_t search_config;

  BDD bdd;
  Targets targets;
  Profiler profiler;
  std::unique_ptr<Heuristic> heuristic;

public:
  SearchEngine(const BDD &bdd, HeuristicOption hopt, const Profiler &profiler, const targets_config_t &targets_config,
               const search_config_t &search_config);

  SearchEngine(const SearchEngine &)            = delete;
  SearchEngine(SearchEngine &&)                 = delete;
  SearchEngine &operator=(const SearchEngine &) = delete;
  ~SearchEngine()                               = default;

  search_report_t search();
};

} // namespace LibSynapse