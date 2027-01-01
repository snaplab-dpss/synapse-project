#include <LibSynapse/Modules/Tofino/DataStructures/CacheTable.h>

#include <algorithm>
#include <iostream>

namespace LibSynapse {
namespace Tofino {

namespace {

constexpr const bits_t VALUE_SIZE = 32;

std::string build_table_name(DS_ID id, bdd_node_id_t table_num) { return id + "_table_" + std::to_string(table_num); }

Digest build_digest(DS_ID id, std::vector<bits_t> fields, u8 digest_type) {
  fields.push_back(VALUE_SIZE);
  return Digest(id + "_digest", fields, digest_type);
}

} // namespace

CacheTable::CacheTable(DS_ID _id, u32 _capacity, const std::vector<bits_t> &_keys_sizes, u8 _digest_type)
    : DS(DSType::CacheTable, false, _id), capacity(_capacity), keys_sizes(_keys_sizes), value_size(VALUE_SIZE),
      digest(build_digest(_id, _keys_sizes, _digest_type)) {
  assert(capacity > 0 && "Capacity must be greater than 0");
  assert(!keys_sizes.empty() && "Keys must not be empty");
}

CacheTable::CacheTable(const CacheTable &other)
    : DS(other.type, other.primitive, other.id), capacity(other.capacity), keys_sizes(other.keys_sizes), value_size(other.value_size),
      tables(other.tables), digest(other.digest), derived_keys(other.derived_keys) {}

DS *CacheTable::clone() const { return new CacheTable(*this); }

void CacheTable::debug() const {
  std::cerr << "\n";
  std::cerr << "======== CACHE TABLE ========\n";
  std::cerr << "ID:         " << id << "\n";
  std::cerr << "Entries:    " << capacity << "\n";
  std::cerr << "Value size: " << value_size << "\n";
  for (const Table &table : tables) {
    table.debug();
  }
  digest.debug();
  std::cerr << "=============================\n";
}

std::vector<std::unordered_set<const DS *>> CacheTable::get_internal() const {
  std::vector<std::unordered_set<const DS *>> internal_ds;

  internal_ds.emplace_back();
  for (const Table &table : tables) {
    internal_ds.back().insert(&table);
  }
  internal_ds.back().insert(&digest);

  return internal_ds;
}

std::unordered_set<DS_ID> CacheTable::get_primitives_of_other_call_sites(uint64_t call_site) const {
  const DS_ID own = build_table_name(id, call_site);
  std::unordered_set<DS_ID> others;
  for (const Table &table : tables) {
    if (table.id != own) {
      others.insert(table.id);
    }
  }
  return others;
}

bool CacheTable::has_table(bdd_node_id_t op) const { return get_table(op) != nullptr; }

const Table *CacheTable::get_table(bdd_node_id_t op) const {
  const std::string table_id = build_table_name(id, op);
  for (const Table &table : tables) {
    if (table.id == table_id)
      return &table;
  }
  return nullptr;
}

DS_ID CacheTable::add_table(bdd_node_id_t op) {
  Table new_table(build_table_name(id, op), capacity, keys_sizes, {value_size}, TimeAware::No);
  tables.push_back(new_table);
  return new_table.id;
}

void CacheTable::remove_table(bdd_node_id_t op) {
  const std::string table_id = build_table_name(id, op);
  tables.erase(std::remove_if(tables.begin(), tables.end(), [&table_id](const Table &table) { return table.id == table_id; }), tables.end());
}

} // namespace Tofino
} // namespace LibSynapse
