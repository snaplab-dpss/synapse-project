#include <LibSynapse/Walk.h>
#include <LibSynapse/Search.h>
#include <LibSynapse/Visualizers/EPVisualizer.h>
#include <LibSynapse/Visualizers/SSVisualizer.h>
#include <LibSynapse/GlobalStats.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>

#include <LibBDD/Visitors/BDDVisualizer.h>

#include <LibCore/Debug.h>

#include <fstream>
#include <chrono>
#include <iomanip>
#include <cmath>

namespace LibSynapse {

using LibBDD::BDDNodeVisitAction;
using LibBDD::BDDViz;

using LibCore::int2hr;
using LibCore::pps2bps;
using LibCore::scientific;

using std::chrono::duration_cast;
using std::chrono::seconds;
using std::chrono::steady_clock;

namespace {
struct search_step_report_t {
  const EP *chosen;
  const BDDNode *current;

  std::vector<TargetType> targets;
  std::vector<std::string> name;
  std::vector<std::vector<ep_id_t>> gen_ep_ids;
  std::vector<std::vector<std::string>> gen_ep_scores;

  search_step_report_t(const EP *_chosen, const BDDNode *_current) : chosen(_chosen), current(_current) {}

  void save(const ModuleFactory *modgen, const std::vector<impl_t> &implementations, const Heuristic *heuristic) {
    if (implementations.empty()) {
      return;
    }

    targets.push_back(modgen->get_target());
    name.push_back(modgen->get_name());
    gen_ep_ids.emplace_back();
    gen_ep_scores.emplace_back();

    for (const impl_t &impl : implementations) {
      ep_id_t next_ep_id = impl.result->get_id();
      gen_ep_ids.back().push_back(next_ep_id);
      std::stringstream score;
      score << heuristic->get_score(impl.result.get());
      gen_ep_scores.back().push_back(score.str());
    }
  }
};

void log_search_iteration(const search_step_report_t &report, const search_meta_t &search_meta) {
  const TargetType platform = report.chosen->get_active_target();
  const EPMeta &meta        = report.chosen->get_meta();

  std::cerr << "\n";
  std::cerr << "==========================================================\n";
  std::cerr << "EP ID:      " << report.chosen->get_id() << "\n";
  std::cerr << "Target:     " << platform << "\n";

  if (report.chosen->has_active_leaf()) {
    EPLeaf leaf = report.chosen->get_active_leaf();
    if (leaf.node) {
      const Module *module = leaf.node->get_module();
      std::cerr << "Leaf:       " << module->get_name() << "\n";
    }
  }

  std::cerr << "Node:       " << report.current->dump(true, true) << "\n";

  assert((report.targets.size() == report.name.size() && report.targets.size() == report.gen_ep_ids.size()) && "Mismatch in the number of targets");

  for (size_t i = 0; i < report.targets.size(); i++) {
    std::stringstream ep_ids;

    ep_ids << "[";
    for (size_t j = 0; j < report.gen_ep_ids[i].size(); j++) {
      if (j != 0) {
        ep_ids << ",";
      }
      ep_ids << report.gen_ep_ids[i][j] << "=" << report.gen_ep_scores[i][j];
    }
    ep_ids << "]";

    std::cerr << "MATCH:      " << report.targets[i] << "::" << report.name[i] << " -> " << report.gen_ep_ids[i].size() << " (" << ep_ids.str()
              << ") EPs\n";
  }

  std::cerr << "------------------------------------------\n";
  std::cerr << "Progress:         " << std::fixed << std::setprecision(2) << 100 * meta.get_bdd_progress() << " %\n";
  std::cerr << "Elapsed:          " << search_meta.elapsed_time << " s\n";
  std::cerr << "Backtracks:       " << int2hr(search_meta.backtracks) << "\n";
  std::cerr << "Tput mispred.:    " << int2hr(search_meta.tput_speculation_mispredictions) << "\n";
  std::cerr << "Branching factor: " << search_meta.branching_factor << "\n";
  std::cerr << "Avg BDD size:     " << int2hr(search_meta.avg_bdd_size) << "\n";
  std::cerr << "Design space:     10^" << search_meta.log10_design_space << "\n";
  std::cerr << "Current SS size:  " << int2hr(search_meta.ss_size) << "\n";
  std::cerr << "Search Steps:     " << int2hr(search_meta.steps) << "\n";
  std::cerr << "Speculations:     " << int2hr(GlobalStats::num_speculated_modules) << " modules, " << int2hr(GlobalStats::num_phase1_speculations)
            << "/" << int2hr(GlobalStats::num_phase2_speculations) << " comparisons (phase 1/2), " << int2hr(GlobalStats::num_context_copies)
            << " context copies, " << GlobalStats::total_time_spent_speculating / 1000000 << " s in modules, "
            << GlobalStats::total_time_phase1 / 1000000 << " s in phase 1, " << GlobalStats::total_time_phase2 / 1000000 << " s in phase 2\n";
  {
    size_t actions = 0, ops = 0;
    const Tofino::TofinoContext *tofino_ctx = report.chosen->get_ctx().get_target_ctx<Tofino::TofinoContext>();
    if (tofino_ctx) {
      for (const auto &[_, ds] : tofino_ctx->get_data_structures().get_data_per_id()) {
        if (const Tofino::ComputeAction *action = dynamic_cast<const Tofino::ComputeAction *>(ds)) {
          actions++;
          ops += action->ops.size();
        }
      }
    }
    std::cerr << "Compute actions:  " << actions << " (" << ops << " ops); speculated steps: " << int2hr(GlobalStats::num_spec_compute_appended)
              << " appended, " << int2hr(GlobalStats::num_spec_compute_new_action) << " new, " << int2hr(GlobalStats::num_spec_compute_recirculated)
              << " recirculated; ops reused across paths: " << int2hr(GlobalStats::num_compute_ops_reused) << " ("
              << int2hr(GlobalStats::num_compute_ops_shape_shared) << " by shape, " << int2hr(GlobalStats::num_compute_ops_loop_shared)
              << " by loop iteration); deduped on their own path: " << int2hr(GlobalStats::num_compute_ops_deduped)
              << "; loop detections: " << int2hr(GlobalStats::num_loop_detections) << "\n";
  }
  std::cerr << "Hot nodes -> ctrl:";
  for (const auto &[node_id, n] : GlobalStats::hot_nodes_speculated_to_controller) {
    std::cerr << " " << node_id << "x" << n;
  }
  std::cerr << "\n";
  std::cerr << "Unfinished EPs:   " << int2hr(search_meta.unfinished_eps) << "\n";
  std::cerr << "Finished EPs:     " << int2hr(search_meta.finished_eps) << "\n";

  if (report.gen_ep_ids.empty()) {
    std::cerr << "\n";
    std::cerr << "*** DEAD END ***: No module can handle this BDD node in the current context.\n";
    std::cerr << "Deleting solution from search space.\n";
  }

  std::cerr << "==========================================================\n";
}

void peek_search_space(const std::vector<impl_t> &new_implementations, const std::vector<ep_id_t> &peek, SearchSpace *search_space) {
  for (const impl_t &impl : new_implementations) {
    if (std::find(peek.begin(), peek.end(), impl.result->get_id()) != peek.end()) {
      impl.result->debug();
      ProfilerViz::visualize(impl.result->get_bdd(), impl.result->get_ctx().get_profiler(), false);
      EPViz::visualize(impl.result.get(), false);
      SSViz::visualize(search_space, impl.result.get(), false);
      dbg_pause();
    }
  }
}

void peek_backtrack(const EP *ep, SearchSpace *search_space, bool pause_and_show_on_backtrack) {
  if (pause_and_show_on_backtrack) {
    std::cerr << "Backtracked to " << ep->get_id() << "\n";
    ep->debug();
    BDDViz::visualize(ep->get_bdd(), false);
    EPViz::visualize(ep, false);
    SSViz::visualize(search_space, ep, true);
  }
}

std::unique_ptr<Heuristic> build_heuristic(HeuristicOption hopt, bool not_greedy, const std::vector<ep_id_t> &forced_search_decisions, const BDD &bdd,
                                           const Targets &targets, const targets_config_t &targets_config, const Profiler &profiler) {
  std::unique_ptr<HeuristicCfg> heuristic_cfg = build_heuristic_cfg(hopt);
  heuristic_cfg->set_forced_search_decisions(forced_search_decisions);
  std::unique_ptr<EP> starting_ep      = std::make_unique<EP>(bdd, targets.get_view(), targets_config, profiler);
  std::unique_ptr<Heuristic> heuristic = std::make_unique<Heuristic>(std::move(heuristic_cfg), std::move(starting_ep), !not_greedy);
  return heuristic;
}
} // namespace

SearchEngine::SearchEngine(const BDD &_bdd, HeuristicOption _hopt, const Profiler &_profiler, const targets_config_t &_targets_config,
                           const search_config_t &_search_config)
    : targets_config(_targets_config), search_config(_search_config), bdd(_bdd), targets(Targets(_targets_config)), profiler(_profiler),
      heuristic(build_heuristic(_hopt, search_config.not_greedy, search_config.forced_search_decisions, bdd, targets, targets_config, profiler)) {}

search_report_t SearchEngine::search() {
  heuristic->get_mutable_cfg()->mispredictions_to_correct = search_config.mispredictions_to_correct;

  const auto start_search                   = steady_clock::now();
  std::unique_ptr<SearchSpace> search_space = std::make_unique<SearchSpace>(heuristic->get_cfg());

  search_meta_t meta;
  bdd.get_root()->visit_nodes([&meta](const BDDNode *node) {
    const bdd_node_id_t id         = node->get_id();
    meta.avg_children_per_node[id] = 0;
    meta.visits_per_node[id]       = 0;
    return BDDNodeVisitAction::Continue;
  });

  Walk::configure({search_config.walk_file, search_config.walk_interactive});

  while (!heuristic->is_finished()) {
    meta.elapsed_time = duration_cast<seconds>(steady_clock::now() - start_search).count();

    std::unique_ptr<EP> ep = heuristic->pop_next_unfinished();
    search_space->activate_leaf(ep.get());

    meta.avg_bdd_size *= meta.steps;
    meta.avg_bdd_size += ep->get_bdd()->size();
    meta.steps++;
    meta.avg_bdd_size /= meta.steps;

    if (search_space->is_backtrack()) {
      meta.backtracks++;
      peek_backtrack(ep.get(), search_space.get(), search_config.pause_and_show_on_backtrack);
    }

    const BDDNode *node = ep->get_next_node();
    ep->get_mutable_ctx().sync_active_leaf(ep.get());
    search_step_report_t report(ep.get(), node);
    Walk::begin_step(ep.get(), node);

    double &avg_node_children = meta.avg_children_per_node[node->get_id()];
    int &node_visits          = meta.visits_per_node[node->get_id()];

    std::vector<impl_t> new_implementations;

    u64 children = 0;
    for (const std::unique_ptr<Target> &target : targets.elements) {
      for (const std::unique_ptr<ModuleFactory> &factory : target->module_factories) {
        std::vector<impl_t> implementations =
            factory->implement(ep.get(), node, bdd.get_mutable_symbol_manager(), !search_config.no_reorder, search_config.assert_integrity);

        if (target->type == TargetType::Tofino) {
          children += implementations.size();
        }

        GlobalStats::num_execution_plans_generated += implementations.size();

        search_space->add_to_active_leaf(ep.get(), node, factory.get(), implementations);
        report.save(factory.get(), implementations, heuristic.get());
        Walk::offered(factory.get(), implementations, heuristic.get());
        new_implementations.insert(new_implementations.end(), std::make_move_iterator(implementations.begin()),
                                   std::make_move_iterator(implementations.end()));
      }
    }

    if (children > 1) {
      avg_node_children *= node_visits;
      avg_node_children += children;
      node_visits++;
      avg_node_children /= node_visits;

      meta.branching_factor = 0;
      for (const auto &kv : meta.avg_children_per_node)
        meta.branching_factor += std::max(1.0, kv.second);
      meta.branching_factor /= meta.avg_children_per_node.size();

      double log10_design_space = 0;
      for (const auto &kv : meta.avg_children_per_node) {
        const double choices = std::floor(kv.second);
        if (choices > 1) {
          log10_design_space += std::log10(choices);
        }
      }
      meta.log10_design_space = static_cast<u32>(std::floor(log10_design_space));
    }

    meta.ss_size        = search_space->get_size();
    meta.unfinished_eps = heuristic->unfinished_size();
    meta.finished_eps   = heuristic->finished_size();

    if (const std::optional<misprediction_t> misprediction = heuristic->correct_speculation(ep.get(), node, new_implementations)) {
      meta.tput_speculation_mispredictions++;
      std::cerr << "MISPREDICTION: node " << misprediction->node << ": " << int2hr(misprediction->speculated) << " -> "
                << int2hr(misprediction->observed) << " (target " << int2hr(misprediction->target) << ", " << misprediction->mispredictions_at_node
                << " seen)\n";
    }

    log_search_iteration(report, meta);
    peek_search_space(new_implementations, search_config.peek, search_space.get());

    if (new_implementations.empty() && !search_config.allow_deadends) {
      Walk::dump_step();
      ep->debug();

      const std::filesystem::path bdd_path{"deadend-bdd.dot"};
      const std::filesystem::path ep_path{"deadend-ep.dot"};
      const std::filesystem::path ss_path{"deadend-ss.dot"};

      ProfilerViz::dump_to_file(ep->get_bdd(), ep->get_ctx().get_profiler(), bdd_path);
      EPViz::dump_to_file(ep.get(), ep_path);
      SSViz::dump_to_file(search_space.get(), ep.get(), ss_path);

      panic("Dead end reached! No module can handle this BDD node in the current context.\n"
            "Dumping:\n"
            "  BDD: %s\n"
            "  EP:  %s\n"
            "  SS:  %s",
            std::filesystem::absolute(bdd_path).string().c_str(), std::filesystem::absolute(ep_path).string().c_str(),
            std::filesystem::absolute(ss_path).string().c_str());
    }

    // A walk decides which child leads, before the children reach the heuristic (see Walk.h).
    const Walk::choice_t choice = Walk::choose();
    switch (choice.kind) {
    case Walk::choice_t::Kind::None:
      break;
    case Walk::choice_t::Kind::Force:
      heuristic->get_mutable_cfg()->add_forced_decision(choice.ep);
      break;
    case Walk::choice_t::Kind::Stop: {
      const std::filesystem::path bdd_path{"walk-bdd.dot"};
      const std::filesystem::path ep_path{"walk-ep.dot"};
      const std::filesystem::path ss_path{"walk-ss.dot"};
      const std::filesystem::path targets_path{"walk-targets.txt"};
      ProfilerViz::dump_to_file(ep->get_bdd(), ep->get_ctx().get_profiler(), bdd_path);
      EPViz::dump_to_file(ep.get(), ep_path);
      SSViz::dump_to_file(search_space.get(), ep.get(), ss_path);
      ep->get_ctx().dump_targets(targets_path);
      std::cerr << "[walk] stopped at plan " << ep->get_id() << ". Dumped:\n"
                << "  BDD:     " << std::filesystem::absolute(bdd_path).string() << "\n"
                << "  EP:      " << std::filesystem::absolute(ep_path).string() << "\n"
                << "  SS:      " << std::filesystem::absolute(ss_path).string() << "\n"
                << "  targets: " << std::filesystem::absolute(targets_path).string() << "\n";
      exit(2);
    }
    }

    heuristic->add(std::move(new_implementations));
  }

  meta.ss_size        = search_space->get_size();
  meta.unfinished_eps = heuristic->unfinished_size();
  meta.finished_eps   = heuristic->finished_size();

  std::unique_ptr<const EP> winner                       = heuristic->pop_best_finished();
  const Score score                                      = heuristic->get_score(winner.get());
  const std::vector<heuristic_metadata_t> heuristic_meta = heuristic->get_cfg()->get_metadata(winner.get());
  const pps_t tput_estimation_pps                        = winner->estimate_tput_pps();
  const bytes_t avg_pkt_size                             = profiler.get_avg_pkt_bytes();
  const bps_t tput_estimation_bps                        = pps2bps(tput_estimation_pps, avg_pkt_size);

  search_report_t report{
      heuristic->get_cfg()->name, std::move(winner), std::move(search_space), score, heuristic_meta, meta, tput_estimation_pps, tput_estimation_bps,
  };

  return report;
}
} // namespace LibSynapse