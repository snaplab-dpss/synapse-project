#pragma once

#include <functional>

#include <LibSynapse/Modules/Module.h>
#include <LibSynapse/Modules/ModuleFactory.h>
#include <LibSynapse/Modules/Tofino/TofinoContext.h>
#include <LibSynapse/Modules/Tofino/DataStructures/DataStructures.h>

namespace LibSynapse {
namespace Tofino {

class TofinoModule : public Module {
public:
  TofinoModule(ModuleType _type, const std::string &_name, const BDDNode *_node) : Module(_type, TargetType::Tofino, _name, _node) {}

  TofinoModule(ModuleType _type, TargetType _next_type, const std::string &_name, const BDDNode *_node)
      : Module(_type, TargetType::Tofino, _next_type, _name, _node) {}

  virtual std::unordered_set<DS_ID> get_generated_ds() const { return {}; }
  virtual Symbols get_created_symbols() const { return {}; }
};

struct map_table_data_t {
  addr_t obj;
  u32 capacity;
  klee::ref<klee::Expr> original_key;
  std::vector<klee::ref<klee::Expr>> keys;
  klee::ref<klee::Expr> value;
  std::optional<symbol_t> hit;
  TimeAware time_aware;
};

struct cache_table_data_t {
  addr_t obj;
  u32 capacity;
  klee::ref<klee::Expr> original_key;
  std::vector<klee::ref<klee::Expr>> keys;
  klee::ref<klee::Expr> value;
  std::optional<symbol_t> hit; // of a lookup
};

struct decision_tree_data_t {
  addr_t obj;
  u32 capacity;
  std::vector<u32> max_bins;
  std::vector<klee::ref<klee::Expr>> features; // one 32-bit value per feature
  klee::ref<klee::Expr> prediction;
};

struct register_modification_t {
  RegisterModificationKind kind;
  klee::ref<klee::Expr> operand; // at the cell's width
  const LibBDD::Call *absorbed;  // the min/max call between the borrow and the return, for Min and Max
};

struct map_set_table_data_t {
  addr_t obj;
  u32 capacity;
  klee::ref<klee::Expr> original_key;
  std::vector<klee::ref<klee::Expr>> keys;
  symbol_t index;
  std::optional<symbol_t> hit;
};

struct vector_table_data_t {
  addr_t obj;
  u32 capacity;
  klee::ref<klee::Expr> key;
  klee::ref<klee::Expr> value;
};

struct dchain_table_data_t {
  addr_t obj;
  u32 capacity;
  klee::ref<klee::Expr> key;
  std::optional<symbol_t> hit;
};

struct vector_register_data_t {
  addr_t obj;
  u32 capacity;
  klee::ref<klee::Expr> index;
  klee::ref<klee::Expr> value;
  klee::ref<klee::Expr> write_value;
  std::unordered_set<RegisterActionType> actions;
  bool paired = false;
  // The cell is one value, and its register entry keeps a second one beside it: the value a swap
  // displaced, which the register action returns.
  bool shadowed        = false;
  bool single_register = false;
};

class TofinoModuleFactory : public ModuleFactory {
protected:
  ModuleType type;
  TargetType target;

public:
  // A pass ends with a forwarding decision and the forwarding table; a crossing drops a header after them.
  static constexpr int STAGES_ENDING_AN_INGRESS_PASS = 2;
  static constexpr int STAGES_ENDING_A_CROSSING      = 3;

  TofinoModuleFactory(ModuleType _type, const std::string &_name) : ModuleFactory(_type, TargetType::Tofino, _name) {}

  bool can_continue_from(const EP *ep, const BDDNode *node, const impl_t &impl) const override;

  static std::vector<klee::ref<klee::Expr>> get_values_copied_into_recirculation_header(const EP *ep, const BDDNode *node);
  static std::unordered_set<DS_ID> get_crossing_deps(const EP *ep, const BDDNode *node);

  static bool was_ds_already_used(const EPNode *leaf, DS_ID ds_id);
  static bool was_ds_already_used(const EPNode *leaf, const speculations_t &speculations, const BDDNode *node, addr_t obj, DSImpl ds_impl,
                                  DS_ID ds_id);

  static bool is_update_forbidden_after_separate_read(const EP *ep, const LibBDD::Call *vector_return);
  static bool is_update_forbidden_after_separate_read(const EP *ep, const speculations_t &speculations, const LibBDD::Call *vector_return);

  static const TofinoContext *get_tofino_ctx(const EP *ep);
  static TofinoContext *get_mutable_tofino_ctx(EP *ep);

  static const TNA &get_tna(const EP *ep);
  static bool fits_register_action_outputs(const Context &ctx, int outputs);
  static TNA &get_mutable_tna(EP *ep);

  static Symbols get_relevant_dataplane_state(const EP *ep, const BDDNode *node);
  static bool expr_fits_in_action(klee::ref<klee::Expr> expr);
  static bool expr_fits_in_action(klee::ref<klee::Expr> expr, size_t max_symbols);
  static bool expr_is_materializable(klee::ref<klee::Expr> expr);

  static std::vector<klee::ref<klee::Expr>> partition_expr_for_registers(const Context &ctx, klee::ref<klee::Expr> expr) {
    return Register::partition_value(ctx.get_target_ctx<TofinoContext>()->get_tna().tna_config.properties, expr, ctx.get_expr_structs());
  }

  static void speculate_sending_to_controller(const EP *ep, const BDDNode *node, Context &ctx, const speculations_t &speculations,
                                              hit_rate_t relative_hr_sent_to_controller, bool local_recirculation_decision, addr_t cached_map,
                                              u32 cache_capacity);

  // ======================================================================
  //  Stateless compute steps (op_*, rotate_left)
  // ======================================================================

  static bool is_compute_module(const Module *module);
  static bool is_run_transparent(ModuleType type);
  static bool is_past_egress_crossing(const EP *ep, const BDDNode *node, const speculations_t &speculations);
  // An unrolled loop is cut at its period: the passes then all run the same iterations, sharing
  // one action set per gress and keeping every pass's carried state alike (the emitted rounds
  // have no holes). The period is the loop's own, the distance between its step groups (a keyed hash
  // takes a message word every two rounds); past the last group, every period of iterations.
  // The reason a cut is due at `node`, when one is: the pass holds a period of a loop and this
  // node is the first past that iteration -- a compute module declines here, so the cut is what
  // the search takes. Nothing is due at a loop's last iteration, or in a loop with no steps.
  // With `speculations`, the lookahead's own steps count as the pass's, and a pass boundary it
  // predicted (a crossing or a recirculation) ends the pass as a placed one does.
  // `pass_start` names a node the lookahead has cut at but not yet recorded as a decision: the
  // first node of the run being speculated, when that run opened a new pass.
  static std::optional<std::string> loop_cut_due(const EP *ep, const BDDNode *node, const speculations_t *speculations = nullptr,
                                                 const BDDNode *pass_start = nullptr);
  // Every way forward from `from` meets a data-structure call before a route: a crossing here
  // would strand that work in the egress, which holds no tables or registers, so the crossing
  // module refuses it (SendToEgress) and the lookahead has to as well.
  static bool data_structure_call_ahead(const BDDNode *from);
  static bool updates_checksum_incrementally(const BDDNode *on_path);

  // An operand of a compute op that the data plane can't read as is (an expression, not a
  // constant or a whole value): computed first as op `op_id` of the ComputeAction
  // `action_id`, one stage ahead. `via_hash`: computed by the hash unit (see
  // is_hash_chain_node), not the ALU.
  struct compute_operand_t {
    klee::ref<klee::Expr> expr;
    std::string op_id;
    DS_ID action_id;
    bool via_hash = false;
  };

  // Whether a compute node's value lives in a slot of the state header: the core of a hash
  // chain -- a rotate_left, or an op whose value feeds one, through the symbols the op nodes
  // produce and read -- and what follows the core short of an xor. A rotate through the hash
  // unit cuts every value an ALU op ties to it into slices, and bf-p4c then packs the whole
  // cluster of such values into one PHV group of twelve 32-bit containers. What enters the
  // slots from outside -- a packet field, a register's value, the clock -- must not join the
  // cluster, so it is read through the hash unit: an xor that takes it is computed by the hash
  // unit, and any other op has it loaded into a slot by the hash unit first.
  // Cached per node id: the classification does not depend on the BDD's order,
  // which reorderings change.
  static bool is_hash_chain_node(const BDD *bdd, const BDDNode *node);
  // Whether a compute node is an xor after the core of a hash chain: it reads a slotted value,
  // directly or through other such nodes, and feeds no rotate. It is computed by the hash unit
  // into a metadata variable: a hash-unit output
  // is not tied to the chain's cluster, so the ops after it are ordinary metadata arithmetic.
  static bool is_hash_chain_post(const BDD *bdd, const BDDNode *node);
  // Whether `expr` reads anything from outside the hash chains: a packet field, a symbol some
  // other call returned, or the output of a compute op off every chain (kept in metadata).
  static bool reads_outside(const BDD *bdd, klee::ref<klee::Expr> expr);

  // What an op of a hash chain does with an operand that reads outside the chain.
  enum class OutsideOperands {
    Keep,   // Not a chain op: nothing special.
    Load,   // The op runs on the ALU: the hash unit loads the value into a slot first.
    Inline, // The op runs on the hash unit itself, which reads the value where it is.
  };

  // The operands among `exprs` (op id = base + suffix) that need computing first: every one
  // that is not a plain value, plus, under `Load`, every plain outside value. An operand that
  // reads only outside values, or that is an xor reading one, is computed by the hash unit
  // (`via_hash`); under `Inline`, outside operands are left to the op.
  static std::vector<compute_operand_t> get_operands_to_compute(const std::string &op_id_base,
                                                                const std::vector<std::pair<std::string, klee::ref<klee::Expr>>> &exprs,
                                                                const BDD *bdd = nullptr, OutsideOperands outside = OutsideOperands::Keep);

  // The compute actions of the run of consecutive compute steps ending at the active leaf
  // (nearest first). A step only shares an action with steps of its own run: no other module
  // or recirculation in between.
  static std::vector<DS_ID> get_compute_run_actions(const EP *ep);
  static std::vector<DS_ID> get_compute_run_actions(const EP *ep, const BDDNode *node, const speculations_t &speculations);

  // Places the ops of one stateless step (op_*, rotate_left) into `ctx`, each appended to an
  // action of the run when one can take it (the run's actions, plus those this builder placed)
  // and in a new action otherwise. In a new pass (after a recirculation) an op only waits for
  // what this builder placed.
  struct ComputeStepBuilder {
    const BDDNode *node;
    TofinoContext *ctx;
    std::vector<DS_ID> run;
    bool full_placer; // The search uses the full placer (ILP fallback); speculation the simple one.
    bool new_pass;
    std::vector<DS_ID> actions;
    std::unordered_map<std::string, DS_ID> placed_ops; // By op id: placing an op twice is a no-op.
    std::unordered_set<DS_ID> path_actions;            // Every compute action on this path, all passes: not shareable by shape.
    std::string why;                                   // Why the last place() produced nothing.
    const EP *ep = nullptr;                            // The plan the step extends (the search's); speculation leaves it empty.

    // The action holding `op`, or empty when no stage can take it (`why` says why).
    std::optional<DS_ID> place(const compute_op_t &op, std::unordered_set<DS_ID> deps);
  };

  // Places every operand as an ALU op through `builder` (sharing the run's actions); fills in
  // the action ids. Empty when one of them can't be placed. `speculations` when speculating.
  static bool place_operand_ops(ComputeStepBuilder &builder, const EP *ep, const BDDNode *node, std::vector<compute_operand_t> &operands,
                                const speculations_t *speculations);

  // Charges the table bf-p4c makes of statements outside data-structure tables (forwarding,
  // rewrites); placement only, the generator emits nothing for it.
  static std::optional<DS_ID> place_statements(ComputeStepBuilder &builder, const EP *ep, const BDDNode *node, const std::string &id,
                                               const std::vector<klee::ref<klee::Expr>> &reads, const speculations_t *speculations);

  // Placement dependencies of an op reading `exprs` (plain ones: their producers; computed
  // ones: their actions).
  static std::unordered_set<DS_ID> get_op_deps(const EP *ep, const BDDNode *node, const std::vector<klee::ref<klee::Expr>> &plain,
                                               const std::vector<compute_operand_t> &computed, const speculations_t *speculations);

  // Places a step's ops through `build` (which returns the action of the step's output).
  using compute_step_builder_fn_t = std::function<std::optional<DS_ID>(ComputeStepBuilder &)>;

  struct compute_step_t {
    std::unique_ptr<EP> ep;
    DS_ID action_id;
  };

  // Implements the stateless compute step `node` on a copy of `ep`. Declines (empty) when no
  // stage can take one of its ops: the search then recirculates or hands the rest to the
  // controller. `why`, when given, receives the builder's reason for declining.
  std::optional<compute_step_t> implement_compute_step(const EP *ep, const BDDNode *node, const compute_step_builder_fn_t &build,
                                                       std::string *why = nullptr, int stages_after = STAGES_ENDING_AN_INGRESS_PASS) const;

  // Speculates the run of consecutive compute steps starting at `node` as one step: the estimate
  // assumes the greedy continuation the search would take anyway (append or new action, hash
  // unit then shifts, recirculate when the depth is exhausted), so one context copy and one
  // candidate comparison serve the whole run instead of one per op. The nodes after the first
  // that got placed are consumed (skip); the run stops before the first op that no longer fits
  // in the current pass (it recirculates when speculated on its own). The search itself still
  // decides op by op with every candidate.
  std::optional<spec_impl_t> speculate_compute_run(const EP *ep, const BDDNode *node, const speculations_t &speculations) const;

  // Speculative counterpart: places the step in the speculation's pipeline, and when it does
  // not fit speculates a recirculation first (charged to the recirculation ports). Declines if it
  // can't be placed even then.
  std::optional<spec_impl_t> speculate_compute_step(const EP *ep, const BDDNode *node, const compute_step_builder_fn_t &build,
                                                    const speculations_t &speculations, int stages_after = STAGES_ENDING_AN_INGRESS_PASS) const;

  // ======================================================================
  //  Map Table
  // ======================================================================

  static MapTable *build_or_reuse_map_table(const EP *ep, const BDDNode *node, const map_table_data_t &data);
  static bool can_build_or_reuse_map_table(const EP *ep, const BDDNode *node, const map_table_data_t &data);

  // ======================================================================
  //  Cache Table
  // ======================================================================

  // Only a lookup gets a match table of its own.
  static CacheTable *build_or_reuse_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup);
  static bool can_build_or_reuse_cache_table(const EP *ep, const BDDNode *node, const cache_table_data_t &data, bool lookup);

  // ======================================================================
  //  Register modifications
  // ======================================================================

  // The one register action (add, min, max or write) a borrow..return pair amounts to, if any.
  static std::optional<register_modification_t> get_register_modification(const TNA &tna, const LibBDD::Call *vector_return);
  static bool is_absorbed_by_register_modification(const TNA &tna, const BDDNode *node);
  static const LibBDD::Call *get_vector_return_computing_min_max(const TNA &tna, const BDDNode *node);

  // ======================================================================
  //  Decision Tree Tables
  // ======================================================================

  static decision_tree_data_t get_decision_tree_data(const Context &ctx, const LibBDD::Call *decision_tree_predict);
  // Trees consulted at the same point of the processing share one set of tables (they never serve
  // the same packet). `deps` defaults to get_stateful_deps.
  static DecisionTreeTables *build_or_reuse_decision_tree_tables(const EP *ep, const BDDNode *node, const decision_tree_data_t &data,
                                                                 const std::optional<std::unordered_set<DS_ID>> &deps = {});
  static bool can_build_or_reuse_decision_tree_tables(const EP *ep, const BDDNode *node, const decision_tree_data_t &data,
                                                      const std::optional<std::unordered_set<DS_ID>> &deps = {});
  // An If whose other arm predicts with the same tables is not skipped (they'd be applied twice).
  static std::unordered_set<bdd_node_id_t> get_ifs_skipped_by_prediction(const EP *ep, const BDDNode *node, const decision_tree_data_t &data,
                                                                         const speculations_t *speculations, const EPNode *from = nullptr);
  // An If whose other arm computes the same hash is not skipped (it'd be applied twice).
  static std::unordered_set<bdd_node_id_t> get_ifs_skipped_by_hash(const EP *ep, const BDDNode *node, klee::ref<klee::Expr> in,
                                                                   const EPNode *from = nullptr);
  // A hash reads no state: only its input's producers and its guards.
  static std::unordered_set<DS_ID> get_hash_deps(const EP *ep, const BDDNode *node, klee::ref<klee::Expr> in);
  static bool is_hash_input_copied(klee::ref<klee::Expr> in, bool symmetric);
  static bool is_register_index_copied(const BDDNode *node, klee::ref<klee::Expr> index);

  // ======================================================================
  //  Map Set Table
  // ======================================================================

  static MapSetTable *build_or_reuse_map_set_table(const EP *ep, const BDDNode *node, const map_set_table_data_t &data);
  static bool can_build_or_reuse_map_set_table(const EP *ep, const BDDNode *node, const map_set_table_data_t &data);

  // ======================================================================
  //  Guarded Map Table
  // ======================================================================

  static GuardedMapTable *build_or_reuse_guarded_map_table(const EP *ep, const BDDNode *node, const map_table_data_t &data);
  static bool can_build_or_reuse_guarded_map_table(const EP *ep, const BDDNode *node, const map_table_data_t &data);

  // ======================================================================
  //  Vector Table
  // ======================================================================

  static VectorTable *build_or_reuse_vector_table(const EP *ep, const BDDNode *node, const vector_table_data_t &data);
  static bool can_build_or_reuse_vector_table(const EP *ep, const BDDNode *node, const vector_table_data_t &data);

  // ======================================================================
  //  Dchain Table
  // ======================================================================

  static DchainTable *build_or_reuse_dchain_table(const EP *ep, const BDDNode *node, const dchain_table_data_t &data);
  static bool can_build_or_reuse_dchain_table(const EP *ep, const BDDNode *node, const dchain_table_data_t &data);

  // ======================================================================
  //  Vector Registers
  // ======================================================================

  static DS_ID build_vector_register_id(addr_t obj);
  // `deps` defaults to get_stateful_deps.
  static VectorRegister *build_or_reuse_vector_register(const EP *ep, const BDDNode *node, const vector_register_data_t &data,
                                                        const std::optional<std::unordered_set<DS_ID>> &deps = {});
  static bool can_build_or_reuse_vector_register(const EP *ep, const BDDNode *node, const vector_register_data_t &data,
                                                 const std::optional<std::unordered_set<DS_ID>> &deps = {});
  // Only what produced the values the access reads, and its guards: registers that don't read each
  // other's results are independent, whatever order the program touches them in.
  static std::unordered_set<DS_ID> get_register_access_deps(const EP *ep, const BDDNode *node, const std::vector<klee::ref<klee::Expr>> &reads);

  // ======================================================================
  //  FCFS Cached Table
  // ======================================================================

  static DS_ID build_fcfs_ct_id(addr_t obj);
  static FCFSCachedTable *get_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj);
  static FCFSCachedTable *build_or_reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity,
                                                 u32 cache_capacity, bool required_additional_table = true);
  static bool can_build_or_reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity, u32 cache_capacity,
                                         bool required_additional_table = true);
  static bool can_reuse_fcfs_ct(const EP *ep, const BDDNode *node, addr_t obj, u32 cache_capacity, bool required_additional_table = true);
  static std::vector<u32> enum_fcfs_ct_cache_capacities(u32 capacity);
  // The chance a cached insert finds its slot free, for a table of `cache_capacity` slots: the mean
  // of the share of the inserted pairs that get a slot of their own (`map_op`, the read before the
  // insert, sees every pair once) and the share of the traffic those pairs carry, measured where
  // the traffic reads the map (its busiest map_get: an NF may insert on one kind of packet and
  // serve another, as when pairs are learned from DNS responses and their data is counted).
  // Ticks of the data plane's clock (ingress_mac_tstamp[47:16]) a cache slot stays claimed after it
  // sends a packet to the controller: a key the controller is installing sends one packet per
  // window and loses the rest, instead of every packet until its entry lands. 8.4 ms covers the
  // controller's install latency when its queue is not full, which is what keeps it from filling.
  static constexpr u64 FCFS_CACHE_PUNT_GATE_TICKS{128};
  static constexpr time_ns_t FCFS_CACHE_PUNT_GATE_TICK_NS{1 << 16};

  // What the controller does for the keys a cache of `map` has no free slot for, handed off at
  // `hand_off`: each waiting key sends one packet per gate window on every pipe its packets reach.
  static std::optional<controller_state_updates_t> get_fcfs_cache_controller_state_updates(const EP *ep, const Context &ctx, const BDDNode *hand_off,
                                                                                           addr_t map, u32 cache_capacity);
  static hit_rate_t get_fcfs_cache_success_rate(const Context &ctx, const BDD *bdd, const BDDNode *map_op, klee::ref<klee::Expr> key,
                                                u32 cache_capacity);
  static hit_rate_t get_fcfs_ct_cache_hit_rate(const Context &ctx, const BDD *bdd, const BDDNode *map_op, klee::ref<klee::Expr> key,
                                               u32 cache_capacity);

  // ======================================================================
  //  FCFS Cached Set
  // ======================================================================

  static DS_ID build_fcfs_cs_id(addr_t obj);
  static FCFSCachedSet *get_fcfs_cs(const EP *ep, const BDDNode *node, addr_t obj);
  static FCFSCachedSet *build_or_reuse_fcfs_cs(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity,
                                               u32 cache_capacity, bool required_additional_table = true);
  static bool can_build_or_reuse_fcfs_cs(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity, u32 cache_capacity,
                                         bool required_additional_table = true);
  static bool can_reuse_fcfs_cs(const EP *ep, const BDDNode *node, addr_t obj, u32 cache_capacity, bool required_additional_table = true);
  static std::vector<u32> enum_fcfs_cs_cache_capacities(u32 capacity);
  static hit_rate_t get_fcfs_cs_cache_hit_rate(const Context &ctx, const BDD *bdd, const BDDNode *map_op, klee::ref<klee::Expr> key,
                                               u32 cache_capacity);

  // ======================================================================
  //  Heavy Hitter Table
  // ======================================================================

  static bool can_build_or_reuse_hh_table(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 capacity,
                                          u32 cms_width, u32 cms_height);
  static HHTable *build_or_reuse_hh_table(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 capacity,
                                          u32 cms_width, u32 cms_height);
  static hit_rate_t get_hh_table_hit_success_rate(const EP *ep, const Context &ctx, const BDDNode *node, addr_t map, klee::ref<klee::Expr> key,
                                                  u32 capacity, u32 cms_width);

  // ======================================================================
  //  Count Min Sketch
  // ======================================================================

  static DS_ID build_cms_id(addr_t obj);
  static bool can_build_or_reuse_cms(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 width,
                                     u32 height);
  static CountMinSketch *build_or_reuse_cms(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 width,
                                            u32 height);
  static bool place_cms(EP *ep, const BDDNode *node, addr_t obj, CountMinSketch *cms, bool queried);

  // ======================================================================
  //  Bloom Filter
  // ======================================================================

  static DS_ID build_bf_id(addr_t obj);
  static bool can_build_or_reuse_bf(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 width,
                                    u32 height);
  static BloomFilter *build_or_reuse_bf(const EP *ep, const BDDNode *node, addr_t obj, const std::vector<klee::ref<klee::Expr>> &keys, u32 width,
                                        u32 height);

  // ======================================================================
  //  LPM
  // ======================================================================

  static LPM *build_lpm(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> original_key,
                        const std::vector<klee::ref<klee::Expr>> &keys);
  static bool can_build_lpm(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> original_key,
                            const std::vector<klee::ref<klee::Expr>> &keys);

  // ======================================================================
  //  Cuckoo Hash Table
  // ======================================================================

  static bool can_build_or_reuse_cuckoo_hash_table(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity);
  static CuckooHashTable *build_or_reuse_cuckoo_hash_table(const EP *ep, const BDDNode *node, addr_t obj, klee::ref<klee::Expr> key, u32 capacity);
  static hit_rate_t get_cuckoo_hash_table_hit_success_rate(const EP *ep, const Context &ctx, const BDDNode *node, addr_t map,
                                                           klee::ref<klee::Expr> key, u32 capacity);

private:
  bool can_open_paths_end_their_pass(const EP *plan) const;
};

} // namespace Tofino
} // namespace LibSynapse