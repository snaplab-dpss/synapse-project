#pragma once

#include <LibSynapse/Synthesizers/HandoffLayout.h>
#include <LibCore/Template.h>
#include <LibCore/Coder.h>
#include <LibSynapse/Visitor.h>
#include <LibBDD/BDD.h>
#include <LibSynapse/Modules/Controller/Controller.h>
#include <LibSynapse/Modules/Tofino/Tofino.h>

#include <klee/Expr/ExprVisitor.h>

#include <filesystem>
#include <stack>
#include <optional>
#include <unordered_set>

namespace LibSynapse {
namespace Controller {

using LibCore::code_t;
using LibCore::coder_t;
using LibCore::indent_t;
using LibCore::marker_t;
using LibCore::Template;

class ControllerSynthesizer : public EPVisitor {
public:
  // `handoff_layout`: the state header the data plane sends along with every packet to the
  // controller, and the symbols its words hold at each hand-off (HandoffLayout.h).
  ControllerSynthesizer(const EP *ep, std::filesystem::path out_file, const handoff_layout_t &handoff_layout = {});

  void synthesize();

  using transpiler_opt_t = u32;

  static constexpr const transpiler_opt_t TRANSPILER_OPT_NO_OPTION      = 0b0;
  static constexpr const transpiler_opt_t TRANSPILER_OPT_INVERT_HEADERS = 0b1;

private:
  class Transpiler : public klee::ExprVisitor::ExprVisitor {
  private:
    std::stack<coder_t> coders;
    const ControllerSynthesizer *synthesizer;
    transpiler_opt_t loaded_opt;

  public:
    Transpiler(const ControllerSynthesizer *synthesizer);

    code_t transpile(klee::ref<klee::Expr> expr, transpiler_opt_t opt = TRANSPILER_OPT_NO_OPTION);

    static code_t type_from_size(bits_t size);
    static code_t type_from_expr(klee::ref<klee::Expr> expr);
    static code_t transpile_literal(u64 value, bits_t size);
    static code_t transpile_constant(klee::ref<klee::Expr> expr);

    Action visitNotOptimized(const klee::NotOptimizedExpr &e);
    Action visitRead(const klee::ReadExpr &e);
    Action visitSelect(const klee::SelectExpr &e);
    Action visitConcat(const klee::ConcatExpr &e);
    Action visitExtract(const klee::ExtractExpr &e);
    Action visitZExt(const klee::ZExtExpr &e);
    Action visitSExt(const klee::SExtExpr &e);
    Action visitAdd(const klee::AddExpr &e);
    Action visitSub(const klee::SubExpr &e);
    Action visitMul(const klee::MulExpr &e);
    Action visitUDiv(const klee::UDivExpr &e);
    Action visitSDiv(const klee::SDivExpr &e);
    Action visitURem(const klee::URemExpr &e);
    Action visitSRem(const klee::SRemExpr &e);
    Action visitNot(const klee::NotExpr &e);
    Action visitAnd(const klee::AndExpr &e);
    Action visitOr(const klee::OrExpr &e);
    Action visitXor(const klee::XorExpr &e);
    Action visitShl(const klee::ShlExpr &e);
    Action visitLShr(const klee::LShrExpr &e);
    Action visitAShr(const klee::AShrExpr &e);
    Action visitEq(const klee::EqExpr &e);
    Action visitNe(const klee::NeExpr &e);
    Action visitUlt(const klee::UltExpr &e);
    Action visitUle(const klee::UleExpr &e);
    Action visitUgt(const klee::UgtExpr &e);
    Action visitUge(const klee::UgeExpr &e);
    Action visitSlt(const klee::SltExpr &e);
    Action visitSle(const klee::SleExpr &e);
    Action visitSgt(const klee::SgtExpr &e);
    Action visitSge(const klee::SgeExpr &e);
  };

  struct var_t {
    code_t name;
    klee::ref<klee::Expr> expr;
    std::optional<addr_t> addr;
    bool is_ptr;
    bool is_buffer;
    bool is_header;

    code_t get_slice(bits_t offset, bits_t size, transpiler_opt_t opt) const;
    code_t get_stem() const;
  };

  class Stack {
  private:
    std::vector<var_t> frames;
    std::unordered_set<code_t> names;

  public:
    Stack()                              = default;
    Stack(const Stack &other)            = default;
    Stack(Stack &&other)                 = default;
    Stack &operator=(const Stack &other) = default;

    void push(const var_t &var);
    void push(const Stack &stack);
    void clear();

    std::optional<var_t> get(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const;
    std::optional<var_t> get_by_addr(addr_t addr) const;
    std::optional<var_t> get_exact(klee::ref<klee::Expr> expr) const;
    std::vector<var_t> get_all() const;
  };

  class Stacks {
  private:
    std::vector<Stack> stacks;

  public:
    Stacks() : stacks(1) {}
    Stacks(const Stacks &other)            = default;
    Stacks(Stacks &&other)                 = default;
    Stacks &operator=(const Stacks &other) = default;

    void push();
    void pop();
    void clear();

    void insert_front(const var_t &var);
    void insert_front(const Stack &stack);

    void insert_back(const var_t &var);
    void insert_back(const Stack &stack);

    Stack squash() const;
    std::optional<var_t> get(klee::ref<klee::Expr> expr, transpiler_opt_t opt) const;
    std::optional<var_t> get_by_addr(addr_t addr) const;
    std::vector<Stack> get_all() const;
  };

  const std::filesystem::path out_file;
  const handoff_layout_t handoff_layout;
  size_t cpu_field_index = 0; // into handoff_layout.cpu_field_padding
  void align_cpu_hdr_extra_field(coder_t &cpu_extra);
  std::unordered_set<code_t> cpu_hdr_extra_fields; // Declared in cpu_hdr_extra_t so far: a symbol two hand-offs ship is one field.
  Template code_template;

  Stacks vars;
  std::unordered_map<std::string, int> reserved_var_names;
  std::vector<code_t> synapse_data_structures_instances;
  std::vector<code_t> state_member_init_list;
  std::vector<ep_node_id_t> code_paths;

  const EP *target_ep;
  Transpiler transpiler;

  void synthesize_nf_init();
  void synthesize_cpu_token_bucket_sweep();
  void synthesize_nf_process();
  void synthesize_state_member_init_list();

  void visit(const EP *ep, const EPNode *ep_node) override final;

  // Tables declared past an egress crossing live in the Egress control block, and bf_rt names
  // them "Egress.<id>". Nothing else about the controller changes: sycon's Table takes the name
  // as a plain string.
  bool in_egress = false;
  const char *gress() const { return in_egress ? "Egress." : "Ingress."; }
  void log(const EPNode *node) const override final;

  Action visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToController *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Tofino::SendToEgress *node) override final;

  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Ignore *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ParseHeader *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DnsGetResponse *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ModifyHeader *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ChecksumUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::If *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Then *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Else *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Forward *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Broadcast *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Drop *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::AbortTransaction *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapTableDelete *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableInsert *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMapSetTableDelete *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableGuardCheck *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneGuardedMapTableDelete *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorTableUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableAllocateNewIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableFreeIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableIsIndexAllocated *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDchainTableRefreshIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainAllocateNewIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainRejuvenateIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainIsIndexAllocated *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DchainFreeIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorRead *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorWrite *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapGet *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapPut *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::MapErase *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ChtAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ChtFindBackend *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::HashObj *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::FindFirstSetBit *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CountTrailingZeros *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ApproximateSquare *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Max *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Min *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::PowerOfTwo *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Divide *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Ln *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::ArithmeticOp *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::RotateLeft *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorRegisterUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneVectorIncOrSwap *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorIncOrSwap *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::VectorPeriodicClear *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Crc32HasherInit *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::Crc32HasherHash *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableRead *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableWrite *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableAllocateAndWrite *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedTableIsIndexAllocated *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetRead *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetWrite *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneFCFSCachedSetAllocateAndWrite *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableRead *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableIsIndexAllocated *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableDelete *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneHHTableOutOfBandUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCMSAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCMSQuery *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterQuery *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneBloomFilterSet *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCuckooHashTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketIsTracing *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketTrace *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketUpdateAndCheck *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::TokenBucketExpire *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterInsert *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneMeterIsTracing *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneLPMLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::LPMAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::LPMUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::LPMLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTableAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTableLookup *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneCacheTablePut *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CacheAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CacheGet *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CachePut *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreeAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreeFromFile *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneDecisionTreePredict *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreeAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreeFromFile *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DecisionTreePredict *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneIntegerAllocatorAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneIntegerAllocatorFreeIndex *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSUpdate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSQuery *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSIncrement *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::CMSCountMin *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterAllocate *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterSet *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::BloomFilterQuery *node) override final;
  Action visit(const EP *ep, const EPNode *ep_node, const Controller::DataplaneExpireItemsSingleMapIteratively *node) override final;

  bool in_nf_init{true};
  void change_to_process_coder() { in_nf_init = false; }
  coder_t &get_current_coder();
  coder_t &get(const std::string &marker);

  code_t create_unique_name(const code_t &name);
  code_t assert_unique_name(const code_t &name);

  using var_alloc_opt_t = u32;

  static constexpr const var_alloc_opt_t NO_OPTION        = 0b0000000;
  static constexpr const var_alloc_opt_t EXACT_NAME       = 0b0000001;
  static constexpr const var_alloc_opt_t IS_CPU_HDR       = 0b0000010;
  static constexpr const var_alloc_opt_t IS_CPU_HDR_EXTRA = 0b0000100;
  static constexpr const var_alloc_opt_t IS_PTR           = 0b0001000;
  static constexpr const var_alloc_opt_t IS_BUFFER        = 0b0010000;
  static constexpr const var_alloc_opt_t IS_HEADER        = 0b0100000;
  static constexpr const var_alloc_opt_t SKIP_ALLOC       = 0b1000000;

  var_t alloc_var(const code_t &name, klee::ref<klee::Expr> expr, std::optional<addr_t> addr, var_alloc_opt_t opt);
  code_path_t alloc_recirc_coder();

  void bind_buffer(const code_t &name, klee::ref<klee::Expr> expr);
  static klee::ref<klee::Expr> dataplane_cell_key(addr_t obj, klee::ref<klee::Expr> index);
  var_t transpile_buffer_decl_and_set(coder_t &coder, const code_t &proposed_name, klee::ref<klee::Expr> expr, bool skip_alloc,
                                      bool memory_image = false);
  void transpile_map_table_decl(const Tofino::MapTable *map_table);
  void transpile_meter_decl(const EP *ep, const Tofino::Meter *meter);
  void transpile_lpm_decl(const Tofino::LPM *lpm);
  void transpile_cache_table_decl(const Tofino::CacheTable *cache_table);
  void transpile_decision_tree_tables_decl(const Tofino::DecisionTreeTables *tables);
  std::unordered_set<DS_ID> declared_decision_tree_tables;
  void transpile_map_set_table_decl(const Tofino::MapSetTable *map_set_table);
  void transpile_guarded_map_table_decl(const Tofino::GuardedMapTable *guarded_map_table);
  void transpile_vector_table_decl(const EP *ep, const Tofino::VectorTable *vector_table);
  void transpile_dchain_table_decl(const Tofino::DchainTable *dchain_table, time_ns_t expiration_time);
  void transpile_vector_register_decl(const Tofino::VectorRegister *vector_register, time_ns_t periodic_clear_interval);
  void transpile_hh_table_decl(const Tofino::HHTable *hh_table, time_ns_t expiration_time);
  void transpile_fcfs_cs_decl(const Tofino::FCFSCachedSet *fcfs_cs, time_ns_t expiration_time);
  void transpile_fcfs_ct_decl(const Tofino::FCFSCachedTable *fcfs_ct, time_ns_t expiration_time);
  void transpile_cms_decl(const Tofino::CountMinSketch *cms, time_ns_t periodic_cleanup_interval);
  void transpile_bf_decl(const Tofino::BloomFilter *bf, time_ns_t periodic_cleanup_interval);

  void abort_transaction(coder_t &coder);

  void dbg_vars() const;

  friend class Transpiler;
};

} // namespace Controller
} // namespace LibSynapse