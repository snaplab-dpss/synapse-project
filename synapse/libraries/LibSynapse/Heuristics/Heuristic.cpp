#include <LibSynapse/Heuristics/Heuristic.h>
#include <LibCore/RandomEngine.h>

#include <LibSynapse/Visualizers/EPVisualizer.h>

namespace LibSynapse {

Heuristic::Heuristic(std::unique_ptr<HeuristicCfg> _config, std::unique_ptr<EP> starting_ep, bool _stop_on_first_solution)
    : config(std::move(_config)), stop_on_first_solution(_stop_on_first_solution) {
  EP *ep = starting_ep.release();
  assert(ep && "Invalid execution plan");

  unfinished_eps.emplace(ep);

  rebuild_execution_plans_sets();
}

bool Heuristic::is_finished() {
  if (stop_on_first_solution && !finished_eps.empty()) {
    return true;
  }

  // TODO: some stopping condition for a non-greedy approach.
  return false;
}

std::unique_ptr<EP> Heuristic::pop_best_finished() { return std::move(finished_eps.extract(finished_eps.begin()).value()); }

void Heuristic::rebuild_execution_plans_sets() {
  auto rebuilder = [this](std::multiset<std::unique_ptr<EP>, ep_cmp_t> &target) {
    std::vector<std::unique_ptr<EP>> backup;
    backup.reserve(target.size());
    while (!target.empty()) {
      backup.push_back(std::move(target.extract(target.begin()).value()));
    }

    auto new_ep_cmp = [this](const std::unique_ptr<EP> &e1, const std::unique_ptr<EP> &e2) { return (*config)(e1.get(), e2.get()); };
    target          = std::multiset<std::unique_ptr<EP>, ep_cmp_t>(new_ep_cmp);

    for (std::unique_ptr<EP> &ep : backup) {
      target.insert(std::move(ep));
    }

    backup.clear();
  };

  rebuilder(unfinished_eps);
  rebuilder(finished_eps);
}

std::unique_ptr<EP> Heuristic::pop_next_unfinished() {
  ep_it_t next_it = get_next_unfinished_it();
  assert(next_it != unfinished_eps.end() && "No more execution plans to pick");

  if (config->mutates(next_it->get())) {
    // Trigger a re-sort with the new mutated heuristic.
    // Otherwise the multiset won't use the new instance (modified).
    rebuild_execution_plans_sets();
    next_it = get_next_unfinished_it();
    assert(next_it != unfinished_eps.end() && "No more execution plans to pick");
  }

  return std::move(unfinished_eps.extract(next_it).value());
}

std::optional<misprediction_t> Heuristic::correct_speculation(const EP *plan, const BDDNode *node, const std::vector<impl_t> &new_implementations) {
  std::vector<const EP *> new_plans;
  new_plans.reserve(new_implementations.size());
  for (const impl_t &impl : new_implementations) {
    new_plans.push_back(impl.result.get());
  }

  const std::optional<misprediction_t> misprediction = config->correct_speculation(plan, node, new_plans);
  if (misprediction && misprediction->changes_scores) {
    rebuild_execution_plans_sets();
  }
  return misprediction;
}

void Heuristic::add(std::vector<impl_t> &&new_implementations) {
  for (impl_t &impl : new_implementations) {
    assert(impl.result && "Invalid execution plan");
    impl.result->set_last_step_reordered(impl.bdd_reordered);
    if (impl.result->get_next_node()) {
      unfinished_eps.insert(std::move(impl.result));
    } else {
      impl.result->get_ctx().get_perf_oracle().assert_final_state();
      finished_eps.insert(std::move(impl.result));
    }
  }

  new_implementations.clear();
}

size_t Heuristic::unfinished_size() const { return unfinished_eps.size(); }
size_t Heuristic::finished_size() const { return finished_eps.size(); }

const HeuristicCfg *Heuristic::get_cfg() const { return config.get(); }

Score Heuristic::get_score(const EP *e) const { return config->score(e); }

Heuristic::ep_it_t Heuristic::get_next_unfinished_it() {
  assert(!unfinished_eps.empty() && "No execution plans to pick");

  ep_it_t it       = unfinished_eps.begin();
  Score best_score = get_score(it->get());

  while (1) {
    const std::unique_ptr<EP> &ep = *it;

    // The random walk stays among plans the ordering holds equal: the same score, and the same
    // answer to whether their last step reordered the BDD (HeuristicCfg::operator()).
    if ((it == unfinished_eps.end()) || (get_score(ep.get()) != best_score) ||
        ep->last_step_reordered() != (*unfinished_eps.begin())->last_step_reordered()) {
      it = unfinished_eps.begin();
    }

    if (SingletonRandomEngine::generate() % 2 == 0) {
      break;
    }

    it++;
  }

  return it;
}

} // namespace LibSynapse