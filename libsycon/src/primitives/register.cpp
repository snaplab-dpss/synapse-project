#include "../../include/sycon/primitives/register.h"

#include "../../include/sycon/config.h"
#include "../../include/sycon/log.h"

namespace sycon {

namespace {

bool table_exists(const std::string &name) {
  const bfrt::BfRtTable *table;
  return cfg.info->bfrtTableFromNameGet(name, &table) == BF_SUCCESS;
}

std::string part_name(const std::string &name, size_t part) { return name + "_part" + std::to_string(part); }

} // namespace

Register::Register(const std::string &_name) : MetaTable(table_exists(_name) ? _name : part_name(_name, 0)), hi_id(0), paired(false) {
  init_fields();

  bf_status_t bf_status = table->dataFieldSizeGet(value_id, &value_size);
  ASSERT_BF_STATUS(bf_status);

  if (!table_exists(_name)) {
    for (size_t part = 1; table_exists(part_name(_name, part)); part++) {
      later_parts.push_back(std::make_shared<Register>(part_name(_name, part)));
    }
  }
}

Register::Register(const Register &other)
    : MetaTable(other), index_id(other.index_id), value_id(other.value_id), hi_id(other.hi_id), paired(other.paired), value_size(other.value_size),
      pipes(other.pipes) {
  init_fields();
  for (const std::shared_ptr<Register> &part : other.later_parts) {
    later_parts.push_back(std::make_shared<Register>(*part));
  }
}

Register &Register::part_of(u32 &i) {
  const u32 part = i / capacity;
  if (part == 0) {
    return *this;
  }
  assert(part - 1 < later_parts.size() && "Index beyond the register");
  i %= capacity;
  return *later_parts[part - 1];
}

size_t Register::get_capacity() const {
  size_t total = capacity;
  for (const std::shared_ptr<Register> &part : later_parts) {
    total += part->capacity;
  }
  return total;
}

void Register::init_fields() {
  init_key({{"$REGISTER_INDEX", &index_id}});

  // Plain register: a single data field "<name>.f1". Struct register (pair): "<name>.lo"/"<name>.hi".
  bf_status_t bf_status = table->dataFieldIdGet(name + ".f1", &value_id);
  if (bf_status == BF_SUCCESS) {
    paired = false;
    return;
  }

  bf_status = table->dataFieldIdGet(name + ".lo", &value_id);
  if (bf_status != BF_SUCCESS) {
    std::vector<bf_rt_id_t> field_ids;
    table->dataFieldIdListGet(&field_ids);
    std::string fields;
    for (bf_rt_id_t field_id : field_ids) {
      std::string field_name;
      table->dataFieldNameGet(field_id, &field_name);
      fields += " " + field_name;
    }
    ERROR("Register %s: neither %s.f1 nor %s.lo found (data fields:%s)", name.c_str(), name.c_str(), name.c_str(), fields.c_str());
  }

  init_data({{name + ".hi", &hi_id}});
  paired = true;
}

std::vector<u32> Register::get_per_pipe(u32 i) {
  if (Register &part = part_of(i); &part != this) {
    return part.get_per_pipe(i);
  }

  key_setup(i);
  data_reset();

  bfrt::BfRtTable::BfRtTableGetFlag flag = bfrt::BfRtTable::BfRtTableGetFlag::GET_FROM_HW;
  bf_status_t bf_status                  = table->tableEntryGet(*session, dev_tgt, *key, flag, data.get());
  ASSERT_BF_STATUS(bf_status);

  std::vector<u64> values_per_pipe;
  bf_status = data->getValue(value_id, &values_per_pipe);
  ASSERT_BF_STATUS(bf_status);
  assert(!values_per_pipe.empty());

  std::vector<u32> values_per_pipe_32b;
  for (u64 value : values_per_pipe) {
    values_per_pipe_32b.push_back(static_cast<u32>(value));
  }

  return values_per_pipe_32b;
}

u32 Register::get(u32 i, u16 pipe) {
  if (Register &part = part_of(i); &part != this) {
    return part.get(i, pipe);
  }

  key_setup(i);
  data_reset();

  bf_rt_target_t target = dev_tgt;
  target.pipe_id        = pipe;

  bfrt::BfRtTable::BfRtTableGetFlag flag = bfrt::BfRtTable::BfRtTableGetFlag::GET_FROM_HW;
  bf_status_t bf_status                  = table->tableEntryGet(*session, target, *key, flag, data.get());
  ASSERT_BF_STATUS(bf_status);

  std::vector<u64> values;
  bf_status = data->getValue(value_id, &values);
  ASSERT_BF_STATUS(bf_status);
  assert(values.size() == 1);

  return static_cast<u32>(values[0]);
}

u32 Register::get_max(u32 i) {
  std::vector<u32> values_per_pipe = get_per_pipe(i);
  return *std::max_element(values_per_pipe.begin(), values_per_pipe.end());
}

u32 Register::get_min(u32 i) {
  std::vector<u32> values_per_pipe = get_per_pipe(i);
  return *std::min_element(values_per_pipe.begin(), values_per_pipe.end());
}

void Register::set(u32 i, u32 value) {
  if (Register &part = part_of(i); &part != this) {
    return part.set(i, value);
  }

  key_setup(i);
  data_setup(value);

  bf_status_t bf_status = table->tableEntryMod(*session, dev_tgt, *key, *data);
  ASSERT_BF_STATUS(bf_status);
}

void Register::set(u32 i, u32 value, u16 pipe_id) {
  if (Register &part = part_of(i); &part != this) {
    return part.set(i, value, pipe_id);
  }

  key_setup(i);
  data_setup(value);

  bf_rt_target_t target = dev_tgt;
  target.pipe_id        = pipe_id;

  bf_status_t bf_status = table->tableEntryMod(*session, target, *key, *data);
  ASSERT_BF_STATUS(bf_status);
}

std::pair<u32, u32> Register::get_pair_max(u32 i) {
  if (Register &part = part_of(i); &part != this) {
    return part.get_pair_max(i);
  }

  assert(paired && "Not a pair register");

  key_setup(i);
  data_reset();

  bfrt::BfRtTable::BfRtTableGetFlag flag = bfrt::BfRtTable::BfRtTableGetFlag::GET_FROM_HW;
  bf_status_t bf_status                  = table->tableEntryGet(*session, dev_tgt, *key, flag, data.get());
  ASSERT_BF_STATUS(bf_status);

  std::vector<u64> lo_per_pipe;
  bf_status = data->getValue(value_id, &lo_per_pipe);
  ASSERT_BF_STATUS(bf_status);

  std::vector<u64> hi_per_pipe;
  bf_status = data->getValue(hi_id, &hi_per_pipe);
  ASSERT_BF_STATUS(bf_status);

  assert(!lo_per_pipe.empty() && lo_per_pipe.size() == hi_per_pipe.size());

  // The live pipe holds the pair; the others hold what the controller last wrote (zeros, or an
  // older pair), so the pair whose count is largest is the live one.
  size_t live = 0;
  for (size_t p = 1; p < hi_per_pipe.size(); p++) {
    if (hi_per_pipe[p] > hi_per_pipe[live]) {
      live = p;
    }
  }

  return {static_cast<u32>(lo_per_pipe[live]), static_cast<u32>(hi_per_pipe[live])};
}

std::pair<u32, u32> Register::get_pair(u32 i, u16 pipe) {
  if (Register &part = part_of(i); &part != this) {
    return part.get_pair(i, pipe);
  }

  assert(paired && "Not a pair register");

  key_setup(i);
  data_reset();

  bf_rt_target_t target = dev_tgt;
  target.pipe_id        = pipe;

  bfrt::BfRtTable::BfRtTableGetFlag flag = bfrt::BfRtTable::BfRtTableGetFlag::GET_FROM_HW;
  bf_status_t bf_status                  = table->tableEntryGet(*session, target, *key, flag, data.get());
  ASSERT_BF_STATUS(bf_status);

  std::vector<u64> lo_values;
  bf_status = data->getValue(value_id, &lo_values);
  ASSERT_BF_STATUS(bf_status);

  std::vector<u64> hi_values;
  bf_status = data->getValue(hi_id, &hi_values);
  ASSERT_BF_STATUS(bf_status);

  assert(lo_values.size() == 1 && hi_values.size() == 1);
  return {static_cast<u32>(lo_values[0]), static_cast<u32>(hi_values[0])};
}

void Register::set_pair(u32 i, u32 lo, u32 hi) {
  if (Register &part = part_of(i); &part != this) {
    return part.set_pair(i, lo, hi);
  }

  assert(paired && "Not a pair register");

  key_setup(i);
  data_setup(lo);

  bf_status_t bf_status = data->setValue(hi_id, static_cast<u64>(hi));
  ASSERT_BF_STATUS(bf_status);

  bf_status = table->tableEntryMod(*session, dev_tgt, *key, *data);
  ASSERT_BF_STATUS(bf_status);
}

void Register::reset_all_entries() {
  // A single stateful-table reset instruction (pipe_stful_table_reset) instead of one entry
  // modification per index: for the tens of thousands of cells the sketches use, the latter
  // holds the session for seconds on the model (and stalls the digest callbacks with it).
  bf_status_t bf_status = table->tableClear(*session, dev_tgt);
  ASSERT_BF_STATUS(bf_status);

  for (const std::shared_ptr<Register> &part : later_parts) {
    part->reset_all_entries();
  }
}

void Register::key_setup(u32 i) {
  table->keyReset(key.get());

  bf_status_t bf_status = key->setValue(index_id, static_cast<u64>(i));
  ASSERT_BF_STATUS(bf_status);
}

void Register::data_setup(u32 value) {
  data_reset();

  bf_status_t bf_status = data->setValue(value_id, static_cast<uint64_t>(value));
  ASSERT_BF_STATUS(bf_status);
}

void Register::data_reset() { table->dataReset(data.get()); }

bits_t Register::get_value_size() const { return value_size; }

void Register::dump(std::ostream &os) const {
  bf_status_t bf_status;
  bfrt::BfRtTable::BfRtTableGetFlag flag = bfrt::BfRtTable::BfRtTableGetFlag::GET_FROM_SW;

  os << "\n";
  os << "================================================\n";
  os << "  Register name: " << name << "\n";

  os << "\n";

  std::unique_ptr<bfrt::BfRtTableKey> key;
  std::unique_ptr<bfrt::BfRtTableData> data;

  bf_status = table->keyAllocate(&key);
  ASSERT_BF_STATUS(bf_status);

  bf_status = table->dataAllocate(&data);
  ASSERT_BF_STATUS(bf_status);

  for (size_t i = 0; i < capacity; i++) {
    bf_status = table->keyReset(key.get());
    ASSERT_BF_STATUS(bf_status);

    bf_status = table->dataReset(data.get());
    ASSERT_BF_STATUS(bf_status);

    bf_status = key->setValue(index_id, static_cast<uint64_t>(i));
    ASSERT_BF_STATUS(bf_status);

    bf_status = table->tableEntryGet(*session, dev_tgt, *key, flag, data.get());
    ASSERT_BF_STATUS(bf_status);

    os << "  [" << std::dec << i << "] = ";

    std::vector<u64> values_per_pipe;
    bf_status = data->getValue(value_id, &values_per_pipe);
    ASSERT_BF_STATUS(bf_status);
    for (size_t i = 0; i < values_per_pipe.size(); i++) {
      os << values_per_pipe[i] << " ";
    }

    if (paired) {
      std::vector<u64> hi_per_pipe;
      bf_status = data->getValue(hi_id, &hi_per_pipe);
      ASSERT_BF_STATUS(bf_status);
      os << "(hi: ";
      for (size_t i = 0; i < hi_per_pipe.size(); i++) {
        os << hi_per_pipe[i] << " ";
      }
      os << ")";
    }

    os << "\n";
  }

  os << "  Entries: " << std::dec << capacity << "\n";
  os << "================================================\n";

  for (const std::shared_ptr<Register> &part : later_parts) {
    part->dump(os);
  }
}

}; // namespace sycon