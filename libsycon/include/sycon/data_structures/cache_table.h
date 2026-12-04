#pragma once

#include <deque>
#include <optional>
#include <unordered_map>

#include "synapse_ds.h"
#include "../config.h"
#include "../primitives/table.h"
#include "../primitives/digest.h"
#include "../field.h"

namespace sycon {

// A cache whose entries are match-table entries. The data plane looks entries up and asks for a
// put with a digest carrying the key and the value; an entry is installed here, and when the cache
// is full the one that was put first makes room for it.
class CacheTable : public SynapseDS {
private:
  std::vector<Table> tables;
  Digest digest;

  u32 capacity;
  bytes_t key_size;
  // For every digested key, these permutations of its fields (by index) are put too, with the same
  // value.
  std::vector<std::vector<u32>> derived_keys;
  std::vector<std::pair<bytes_t, bytes_t>> key_fields; // Each key field's offset and size in the digest.

  std::unordered_map<buffer_t, buffer_t, buffer_hash_t> entries;
  std::deque<buffer_t> oldest_first;

public:
  CacheTable(const std::string &_name, const std::vector<std::string> &table_names, const std::string &digest_name, u32 _capacity,
             const std::vector<std::vector<u32>> &_derived_keys = {})
      : SynapseDS(_name), digest(digest_name), capacity(_capacity), key_size(0), derived_keys(_derived_keys) {
    for (const std::string &table_name : table_names) {
      tables.emplace_back(table_name);
    }

    // The key is what the digest carries ahead of the 4-byte value.
    for (const digest_field_t &field : digest.get_fields()) {
      key_fields.emplace_back(key_size, field.size / 8);
      key_size += field.size / 8;
    }
    assert(key_size > VALUE_SIZE && "The digest must carry a key and a value");
    key_size -= VALUE_SIZE;
    key_fields.pop_back(); // The value.

    digest.register_callback(CacheTable::digest_callback, this);
  }

  bool get(const buffer_t &k, u32 &v) const {
    auto found_it = entries.find(k);
    if (found_it == entries.end()) {
      return false;
    }
    v = found_it->second.get(0, VALUE_SIZE);
    return true;
  }

  void put(const buffer_t &k, u32 v) {
    buffer_t value(VALUE_SIZE);
    value.set(0, VALUE_SIZE, v);
    put(k, value);
  }

private:
  constexpr static bytes_t VALUE_SIZE{4};

  // A key that is already there keeps its age.
  void put(const buffer_t &k, const buffer_t &value) {
    const bool present = entries.find(k) != entries.end();

    if (!present && entries.size() >= capacity) {
      const buffer_t oldest = oldest_first.front();
      oldest_first.pop_front();
      entries.erase(oldest);
      for (Table &table : tables) {
        LOG_DEBUG("[%s] Evict key %s", table.get_name().c_str(), oldest.to_string().c_str());
        table.del_entry(oldest);
      }
    }

    for (Table &table : tables) {
      LOG_DEBUG("[%s] Put key %s value %s", table.get_name().c_str(), k.to_string().c_str(), value.to_string().c_str());

      const std::vector<table_action_t> &actions = table.get_actions();
      assert(actions.size() == 1);
      table.add_or_mod_entry(k, actions[0].name, {value});
    }

    if (!present) {
      oldest_first.push_back(k);
    }
    entries[k] = value;
  }

  static bf_status_t digest_callback(const bf_rt_target_t &bf_rt_tgt, const std::shared_ptr<bfrt::BfRtSession> session,
                                     std::vector<std::unique_ptr<bfrt::BfRtLearnData>> learn_data, bf_rt_learn_msg_hdl *const learn_msg_hdl,
                                     const void *cookie) {
    // The API hands the cookie back const.
    CacheTable *cache_table = const_cast<CacheTable *>(reinterpret_cast<const CacheTable *>(cookie));
    assert(cache_table && "Invalid cookie");

    cfg.begin_dataplane_notification_transaction();

    for (const std::unique_ptr<bfrt::BfRtLearnData> &data_entry : learn_data) {
      const buffer_t digest_buffer = cache_table->digest.get_value(data_entry.get());
      const buffer_t key           = digest_buffer.get_slice(0, cache_table->key_size);
      const buffer_t value         = digest_buffer.get_slice(cache_table->key_size, VALUE_SIZE);
      cache_table->put(key, value);
      for (const std::vector<u32> &fields : cache_table->derived_keys) {
        buffer_t derived(cache_table->key_size);
        bytes_t offset = 0;
        for (u32 field : fields) {
          const auto [from, size] = cache_table->key_fields.at(field);
          for (bytes_t i = 0; i < size; i++) {
            derived[offset + i] = static_cast<u8>(digest_buffer.get(from + i, 1));
          }
          offset += size;
        }
        cache_table->put(derived, value);
      }
    }

    cache_table->digest.notify_ack(learn_msg_hdl);

    cfg.commit_dataplane_notification_transaction();

    return BF_SUCCESS;
  }
};

} // namespace sycon
