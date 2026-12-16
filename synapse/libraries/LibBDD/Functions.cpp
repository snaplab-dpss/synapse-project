#include <LibBDD/Functions.h>
#include <LibCore/Debug.h>

#include <unordered_map>

namespace LibBDD {

namespace {

const std::unordered_map<std::string, function_t> functions{
    {"current_time", {{"next_time"}, StateEffect::None}},
    {"packet_receive", {{"DEVICE", "pkt_len"}, StateEffect::None}},
    {"start_time", {{}, StateEffect::None}},

    {"packet_borrow_next_chunk", {{}, StateEffect::None}},
    {"packet_return_chunk", {{}, StateEffect::None}},
    {"packet_get_unread_length", {{}, StateEffect::None}},
    {"packet_state_total_length", {{}, StateEffect::None}},
    {"packet_send", {{}, StateEffect::None}},
    {"packet_free", {{}, StateEffect::None}},

    {"loop_invariant_consume", {{}, StateEffect::None}},
    {"loop_invariant_produce", {{}, StateEffect::None}},

    {"map_allocate", {{"map_allocation_succeeded"}, StateEffect::Stores}},
    {"map_get", {{"map_has_this_key", "allocated_index"}, StateEffect::None}},
    {"map_put", {{}, StateEffect::Stores}},
    {"map_erase", {{}, StateEffect::Stores}},
    {"map_size", {{"map_size"}, StateEffect::None}},

    {"vector_allocate", {{"vector_alloc_success"}, StateEffect::Stores}},
    {"vector_borrow", {{"vector_data"}, StateEffect::None}},
    {"vector_return", {{}, StateEffect::Stores}},
    {"vector_sample_lt", {{"found_sample", "sample_index"}, StateEffect::None}},
    {"vector_periodic_clear", {{"cleared"}, StateEffect::Stores}},
    {"vector_inc_or_swap", {{"pair_out"}, StateEffect::Stores}},

    {"dchain_allocate", {{"is_dchain_allocated"}, StateEffect::Stores}},
    {"dchain_is_index_allocated", {{"is_index_allocated"}, StateEffect::None}},
    {"dchain_allocate_new_index", {{"not_out_of_space", "new_index"}, StateEffect::Stores}},
    {"dchain_rejuvenate_index", {{}, StateEffect::Stores}},
    {"dchain_free_index", {{}, StateEffect::Stores}},

    {"cms_allocate", {{"cms_allocation_succeeded"}, StateEffect::Stores}},
    {"cms_count_min", {{"min_estimate"}, StateEffect::None}},
    {"cms_increment", {{}, StateEffect::Stores}},
    {"cms_periodic_cleanup", {{"cleanup_success"}, StateEffect::Stores}},

    {"bf_allocate", {{"bf_allocation_succeeded"}, StateEffect::Stores}},
    {"bf_set", {{}, StateEffect::Stores}},
    {"bf_query", {{"bf_query_estimate"}, StateEffect::None}},
    {"bf_periodic_cleanup", {{"cleanup_success"}, StateEffect::Stores}},

    {"tb_allocate", {{"tb_allocation_succeeded"}, StateEffect::Stores}},
    {"tb_is_tracing", {{"is_tracing", "index_out"}, StateEffect::None}},
    {"tb_trace", {{"successfuly_tracing", "index_out"}, StateEffect::Stores}},
    {"tb_update_and_check", {{"pass"}, StateEffect::Stores}},
    {"tb_expire", {{"number_of_freed_flows"}, StateEffect::Stores}},

    {"lpm_allocate", {{"lpm_alloc_success"}, StateEffect::Stores}},
    {"lpm_lookup", {{"lpm_lookup_match", "lpm_lookup_result"}, StateEffect::None}},
    {"lpm_update", {{"lpm_update_elem_result"}, StateEffect::Stores}},

    {"cache_allocate", {{"cache_alloc_success"}, StateEffect::Stores}},
    {"cache_get", {{"cache_has_this_key", "cache_value"}, StateEffect::None}},
    {"cache_put", {{}, StateEffect::Stores}},

    {"decision_tree_allocate", {{"decision_tree_alloc_success"}, StateEffect::Stores}},
    {"decision_tree_split", {{"decision_tree_split_success", "decision_tree_left", "decision_tree_right"}, StateEffect::Stores}},
    {"decision_tree_set_value", {{"decision_tree_set_value_success"}, StateEffect::Stores}},
    {"decision_tree_from_file", {{"decision_tree_load_success"}, StateEffect::Stores}},
    {"decision_tree_predict", {{"decision_tree_prediction"}, StateEffect::None}},

    {"rte_lcore_count", {{"lcores"}, StateEffect::None}},
    {"rte_ether_addr_hash", {{"rte_ether_addr_hash"}, StateEffect::None}},

    {"nf_set_rte_ipv4_udptcp_checksum", {{"checksum"}, StateEffect::None}},

    {"expire_items_single_map", {{"number_of_freed_flows"}, StateEffect::Stores}},
    {"expire_items_single_map_iteratively", {{"number_of_freed_flows"}, StateEffect::Stores}},

    {"cht_fill_cht", {{"cht_fill_cht_successful"}, StateEffect::Stores}},
    {"cht_find_preferred_available_backend", {{"chosen_backend", "prefered_backend_found"}, StateEffect::None}},

    {"hash_obj", {{"hash"}, StateEffect::None}},
    {"hash_obj_symmetric", {{"hash"}, StateEffect::None}},

    {"crc32_hasher_init", {{}, StateEffect::Stores}},
    {"crc32_hasher_hash", {{"hash"}, StateEffect::None}},

    {"dns_get_response", {{"dns_name", "dns_address", "dns_response_found"}, StateEffect::None}},

    {"count_trailing_zeros", {{"trailing_zeros"}, StateEffect::None}},
    {"find_first_set_bit", {{"first_set_bit"}, StateEffect::None}},
    {"min", {{"min"}, StateEffect::None}},
    {"max", {{"max"}, StateEffect::None}},
    {"rotate_left", {{"rotated"}, StateEffect::None}},
    {"power_of_two", {{"power_of_two"}, StateEffect::None}},
    {"divide", {{"quotient"}, StateEffect::None}},
    {"approximate_square", {{"approximate_square"}, StateEffect::None}},
    {"ln", {{"ln"}, StateEffect::None}},

    // Unrolled arithmetic (see Unroll.h).
    {"op_add", {{"unrolled"}, StateEffect::None}},
    {"op_sub", {{"unrolled"}, StateEffect::None}},
    {"op_mul", {{"unrolled"}, StateEffect::None}},
    {"op_udiv", {{"unrolled"}, StateEffect::None}},
    {"op_sdiv", {{"unrolled"}, StateEffect::None}},
    {"op_urem", {{"unrolled"}, StateEffect::None}},
    {"op_srem", {{"unrolled"}, StateEffect::None}},
    {"op_and", {{"unrolled"}, StateEffect::None}},
    {"op_or", {{"unrolled"}, StateEffect::None}},
    {"op_xor", {{"unrolled"}, StateEffect::None}},
    {"op_not", {{"unrolled"}, StateEffect::None}},
    {"op_shl", {{"unrolled"}, StateEffect::None}},
    {"op_lshr", {{"unrolled"}, StateEffect::None}},
    {"op_ashr", {{"unrolled"}, StateEffect::None}},
};

} // namespace

const function_t &get_function(const std::string &name) {
  const auto found = functions.find(name);
  if (found == functions.end()) {
    panic("Unknown function '%s'", name.c_str());
  }
  return found->second;
}

} // namespace LibBDD
