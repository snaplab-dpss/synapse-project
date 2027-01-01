#pragma once

#include <LibSynapse/Modules/ModuleFactory.h>
#include <LibSynapse/Heuristics/HeuristicConfig.h>

#include <memory>

namespace LibSynapse {

class Heuristic {
private:
  using ep_cmp_t = std::function<bool(const std::unique_ptr<EP> &, const std::unique_ptr<EP> &)>;
  using ep_it_t  = typename std::set<std::unique_ptr<EP>, HeuristicCfg>::iterator;

  std::unique_ptr<HeuristicCfg> config;
  std::multiset<std::unique_ptr<EP>, ep_cmp_t> unfinished_eps;
  std::multiset<std::unique_ptr<EP>, ep_cmp_t> finished_eps;
  bool stop_on_first_solution;

public:
  Heuristic(std::unique_ptr<HeuristicCfg> config, std::unique_ptr<EP> starting_ep, bool stop_on_first_solution);

  bool is_finished();
  std::optional<misprediction_t> correct_speculation(const EP *plan, const BDDNode *node, const std::vector<impl_t> &new_implementations);
  void add(std::vector<impl_t> &&new_implementations);
  std::unique_ptr<EP> pop_best_finished();
  std::unique_ptr<EP> pop_next_unfinished();

  size_t unfinished_size() const;
  size_t finished_size() const;
  const HeuristicCfg *get_cfg() const;
  HeuristicCfg *get_mutable_cfg() { return config.get(); }
  Score get_score(const EP *e) const;

private:
  void rebuild_execution_plans_sets();
  ep_it_t get_next_unfinished_it();
};

} // namespace LibSynapse