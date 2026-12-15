#include <LibSynapse/Modules/Tofino/DataStructures/Register.h>
#include <LibSynapse/Modules/Tofino/TNA/TNA.h>

#include <iostream>
#include <algorithm>
#include <cassert>

namespace LibSynapse {
namespace Tofino {

Register::Register(const tna_properties_t &properties, DS_ID _id, u32 _capacity, bits_t _index_size, bits_t _value_size,
                   const std::unordered_set<RegisterActionType> &_actions)
    : DS(DSType::Register, true, _id), capacity(_capacity), index_size(_index_size), value_size(_value_size), actions(_actions),
      max_sram_per_register(properties.max_register_sram) {
  assert(_capacity > 0 && "Register entries must be greater than 0");
  assert(value_size <= properties.max_salu_size && "Register value exceeds SALU size");
}

Register::Register(const Register &other)
    : DS(other.type, other.primitive, other.id), capacity(other.capacity), index_size(other.index_size), value_size(other.value_size),
      actions(other.actions), sites(other.sites), paired(other.paired), max_sram_per_register(other.max_sram_per_register),
      may_be_in_parts(other.may_be_in_parts) {}

DS *Register::clone() const { return new Register(*this); }

bits_t Register::get_consumed_sram() const {
  bits_t total = 0;
  for (const bits_t part : get_parts_sram()) {
    total += part;
  }
  return total;
}

std::vector<bits_t> Register::get_parts_sram() const {
  constexpr bits_t spare_sram_block = 1024 * 128;
  const u32 part_capacity           = get_part_capacity();
  std::vector<bits_t> parts;
  for (u32 first = 0; first < capacity; first += part_capacity) {
    const u32 entries = std::min(part_capacity, capacity - first);
    parts.push_back((paired ? 2 : 1) * value_size * entries + spare_sram_block);
  }
  return parts;
}

bits_t Register::get_entry_size() const {
  bits_t field = 1;
  while (field < value_size) {
    field = field == 1 ? 8 : field * 2;
  }
  return (paired ? 2 : 1) * field;
}

u32 Register::get_part_capacity() const {
  const u64 max_entries = max_sram_per_register / get_entry_size();
  if (capacity <= max_entries) {
    return capacity;
  }
  // A power of two, so that the index's high bits name the part and its low bits the entry.
  u32 part_capacity = 1;
  while (2ull * part_capacity <= max_entries) {
    part_capacity *= 2;
  }
  return part_capacity;
}

u32 Register::get_num_parts() const {
  const u32 part_capacity = get_part_capacity();
  return (capacity + part_capacity - 1) / part_capacity;
}

u32 Register::get_num_logical_ids() const { return std::max((u32)actions.size(), sites); }

void Register::debug() const {
  std::cerr << "\n";
  std::cerr << "========== REGISTER ==========\n";
  std::cerr << "ID:        " << id << "\n";
  std::cerr << "Primitive: " << primitive << "\n";
  std::cerr << "Entries:   " << capacity << "\n";

  std::stringstream ss;

  ss << "Actions:  [";
  bool first = true;
  for (RegisterActionType action : actions) {
    if (!first) {
      ss << ", ";
    }
    switch (action) {
    case RegisterActionType::Read:
      ss << "READ";
      break;
    case RegisterActionType::Write:
      ss << "WRITE";
      break;
    case RegisterActionType::Swap:
      ss << "SWAP";
      break;
    case RegisterActionType::Increment:
      ss << "INC";
      break;
    case RegisterActionType::Decrement:
      ss << "DEC";
      break;
    case RegisterActionType::AddValue:
      ss << "ADD_VALUE";
      break;
    case RegisterActionType::AddValueAndReturnOldValue:
      ss << "ADD_VALUE_AND_RETURN_OLD_VALUE";
      break;
    case RegisterActionType::MinValue:
      ss << "MIN_VALUE";
      break;
    case RegisterActionType::MaxValue:
      ss << "MAX_VALUE";
      break;
    case RegisterActionType::SetToOne:
      ss << "SET_TO_ONE";
      break;
    case RegisterActionType::SetToOneAndReturnOldValue:
      ss << "SET_TO_ONE_AND_RETURN_OLD_VALUE";
      break;
    case RegisterActionType::ConditionalSetToOneAndReturnOldValue:
      ss << "CONDITIONAL_SET_TO_ONE_AND_RETURN_OLD_VALUE";
      break;
    case RegisterActionType::IncrementAndReturnNewValue:
      ss << "INC_AND_RETURN_NEW_VALUE";
      break;
    case RegisterActionType::ConditionalIncrementAndReturnOldValue:
      ss << "CONDITIONAL_INC_AND_RETURN_NEW_VALUE";
      break;
    case RegisterActionType::ReadConditionalWrite:
      ss << "READ_CONDITIONAL_WRITE";
      break;
    case RegisterActionType::ReadConditionalWriteReturnOther:
      ss << "READ_CONDITIONAL_WRITE_RETURN_OTHER";
      break;
    case RegisterActionType::CalculateDiff:
      ss << "CALCULATE_DIFF";
      break;
    case RegisterActionType::SampleEveryFourth:
      ss << "SAMPLE_EVERY_FOURTH";
      break;
    case RegisterActionType::QueryTimestamp:
      ss << "QUERY_TIMESTAMP";
      break;
    case RegisterActionType::QueryAndRefreshTimestamp:
      ss << "QUERY_AND_REFRESH_TIMESTAMP";
      break;
    case RegisterActionType::CheckValue:
      ss << "CHECK_VALUE";
      break;
    case RegisterActionType::ClaimIfStale:
      ss << "CLAIM_IF_STALE";
      break;
    case RegisterActionType::IncOrSwap:
      ss << "INC_OR_SWAP";
      break;
    }
    first = false;
  }
  ss << "]\n";

  std::cerr << ss.str();
  std::cerr << "Index sz:  " << index_size << "b\n";
  std::cerr << "Value sz:  " << value_size << "b\n";
  std::cerr << "SRAM:      " << get_consumed_sram() / 8 << " B\n";
  std::cerr << "==============================\n";
}

std::vector<klee::ref<klee::Expr>> Register::partition_value(const tna_properties_t &properties, klee::ref<klee::Expr> value,
                                                             const std::vector<expr_struct_t> &expr_structs) {
  const bits_t max_partition_width                    = properties.max_salu_size;
  const std::vector<klee::ref<klee::Expr>> partitions = break_expr_into_structs_aware_chunks(value, expr_structs, max_partition_width / 8);
  return partitions;
}

} // namespace Tofino
} // namespace LibSynapse