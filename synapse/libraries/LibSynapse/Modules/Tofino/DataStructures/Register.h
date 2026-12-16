#pragma once

#include <LibSynapse/Modules/Tofino/DataStructures/DataStructure.h>
#include <LibCore/Types.h>
#include <LibCore/Expr.h>

#include <vector>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace LibSynapse {
namespace Tofino {

using LibCore::expr_struct_t;

struct tna_properties_t;

enum class RegisterActionType {
  Read,
  Write,
  Swap,
  Increment,
  Decrement,
  AddValue,
  // value = value + x, handing back what the cell held.
  AddValueAndReturnOldValue,
  // value = min/max(value, x), handing back the new cell.
  MinValue,
  MaxValue,
  SetToOne,
  SetToOneAndReturnOldValue,
  ConditionalSetToOneAndReturnOldValue,
  IncrementAndReturnNewValue,
  ConditionalIncrementAndReturnOldValue,
  ReadConditionalWrite,
  ReadConditionalWriteReturnOther,
  CalculateDiff,
  SampleEveryFourth,
  QueryTimestamp,
  QueryAndRefreshTimestamp,
  CheckValue,
  // Claims the slot if its stamp is older than a deadline: the stamp becomes now and the
  // packet is told so. A punt gate: one packet per slot per window goes to the controller.
  ClaimIfStale,
  // A {key, count} pair cell (libnf's vector_inc_or_swap): counts the carried pair if the keys
  // match, swaps it in if the cell is lighter (or always, on an evicting stage), else keeps the
  // cell. Returns the old pair and the SALU predicate telling which happened (Tofino 2).
  IncOrSwap,
};

enum class RegisterModificationKind {
  Add,   // cell + operand; the action returns the cell as it was
  Min,   // min(cell, operand); the action returns the new cell
  Max,   // max(cell, operand); the action returns the new cell
  Write, // operand, whatever the cell held; the action returns the cell as it was
};

enum class RegisterActionOutValueSize { SameAsStoredValue, Bool, UInt8, UInt16, UInt32 };

const std::unordered_map<RegisterActionType, RegisterActionOutValueSize> register_action_types_with_out_value = {
    {RegisterActionType::Read, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::Swap, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::SetToOneAndReturnOldValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::ConditionalSetToOneAndReturnOldValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::IncrementAndReturnNewValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::AddValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::AddValueAndReturnOldValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::MinValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::MaxValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::ConditionalIncrementAndReturnOldValue, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::ReadConditionalWrite, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::ReadConditionalWriteReturnOther, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::CalculateDiff, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::SampleEveryFourth, RegisterActionOutValueSize::SameAsStoredValue},
    {RegisterActionType::QueryTimestamp, RegisterActionOutValueSize::Bool},
    {RegisterActionType::ClaimIfStale, RegisterActionOutValueSize::Bool},
    {RegisterActionType::QueryAndRefreshTimestamp, RegisterActionOutValueSize::Bool},
    {RegisterActionType::CheckValue, RegisterActionOutValueSize::UInt8},
};

struct Register : public DS {
  u32 capacity;
  bits_t index_size;
  bits_t value_size;
  std::unordered_set<RegisterActionType> actions;
  // The places the program accesses the register from. bf-p4c makes a table of each (an action
  // executing it, called from the apply block), all in the register's stage, and a stage holds
  // 16 tables.
  u32 sites = 1;
  // An entry of two fields of `value_size` bits each, which one action tests and writes together.
  bool paired = false;
  bits_t max_sram_per_register;
  // Whether the program can be written with this register in parts: true for the registers
  // whose code in parts is known to compile (a vector's cells).
  bool may_be_in_parts = false;

  Register(const tna_properties_t &properties, DS_ID id, u32 capacity, bits_t index_size, bits_t value_size,
           const std::unordered_set<RegisterActionType> &actions);

  Register(const Register &other);

  DS *clone() const override;
  void debug() const override;

  bits_t get_consumed_sram() const;
  bits_t get_entry_size() const;
  u32 get_part_capacity() const;
  u32 get_num_parts() const;
  std::vector<bits_t> get_parts_sram() const;
  bool is_too_large() const { return get_num_parts() > 1 && !may_be_in_parts; }
  u32 get_num_logical_ids() const;

  static std::vector<klee::ref<klee::Expr>> partition_value(const tna_properties_t &properties, klee::ref<klee::Expr> value,
                                                            const std::vector<expr_struct_t> &expr_structs);
};

} // namespace Tofino
} // namespace LibSynapse