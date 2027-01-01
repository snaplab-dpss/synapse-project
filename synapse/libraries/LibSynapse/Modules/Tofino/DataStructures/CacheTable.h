#pragma once

#include <optional>

#include <LibBDD/Nodes/Node.h>
#include <LibSynapse/Modules/Tofino/DataStructures/DataStructure.h>
#include <LibSynapse/Modules/Tofino/DataStructures/Table.h>
#include <LibSynapse/Modules/Tofino/DataStructures/Digest.h>
#include <LibCore/Types.h>

#include <vector>

namespace LibSynapse {
namespace Tofino {

using LibBDD::bdd_node_id_t;

// A cache whose entries live in match tables. The data plane only looks entries up; a put is a
// digest the controller answers by installing the entry, evicting the oldest one when full.
struct CacheTable : public DS {
  u32 capacity;
  std::vector<bits_t> keys_sizes;
  bits_t value_size;
  std::vector<Table> tables;
  Digest digest;
  // Keys the controller puts too, with the same value, for every key a digest carries: each the
  // digest key's fields in another order (by their index). The puts that follow a put into this
  // cache, made from its digest (CacheTablePut); none when no put was followed.
  std::optional<std::vector<std::vector<u32>>> derived_keys;

  CacheTable(DS_ID id, u32 capacity, const std::vector<bits_t> &keys_sizes, u8 digest_type);

  CacheTable(const CacheTable &other);

  DS *clone() const override;
  void debug() const override;
  std::vector<std::unordered_set<const DS *>> get_internal() const override;

  bool has_table(bdd_node_id_t op) const;
  std::unordered_set<DS_ID> get_primitives_of_other_call_sites(uint64_t call_site) const override;
  const Table *get_table(bdd_node_id_t op) const;
  DS_ID add_table(bdd_node_id_t op);
  void remove_table(bdd_node_id_t op);
};

} // namespace Tofino
} // namespace LibSynapse
