#include "klee/klee.h"
#include <stdlib.h>
#include <stdint.h>
#include "lib/state/cache.h"

struct Cache {
  uint32_t key_size;
};

int cache_allocate(uint32_t capacity, uint32_t key_size, struct Cache **cache_out) {
  klee_trace_ret();
  klee_trace_param_u32(capacity, "capacity");
  klee_trace_param_u32(key_size, "key_size");
  klee_trace_param_ptr(cache_out, sizeof(struct Cache *), "cache_out");

  int allocation_succeeded = klee_int("cache_alloc_success");
  if (allocation_succeeded) {
    *cache_out             = malloc(sizeof(struct Cache));
    (**cache_out).key_size = key_size;
  }

  return allocation_succeeded;
}

int cache_get(struct Cache *cache, void *key, int *value_out) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)cache, "cache");
  klee_trace_param_ptr(key, cache->key_size, "key");
  klee_trace_param_ptr(value_out, sizeof(int), "value_out");

  klee_assert(cache != NULL);

  int cache_has_this_key = klee_int("cache_has_this_key");
  if (cache_has_this_key) {
    *value_out = klee_int("cache_value");
  }

  return cache_has_this_key;
}

void cache_put(struct Cache *cache, void *key, int value) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)cache, "cache");
  klee_trace_param_ptr(key, cache->key_size, "key");
  klee_trace_param_i32(value, "value");

  klee_assert(cache != NULL);
}
