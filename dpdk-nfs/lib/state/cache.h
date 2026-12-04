#ifndef _CACHE_H_INCLUDED_
#define _CACHE_H_INCLUDED_

#include <stdint.h>

// A bounded key -> value store that may forget: a put into a full cache evicts the entry put first
// (FIFO), so only keep what can be recomputed or done without.
struct Cache;

int cache_allocate(uint32_t capacity, uint32_t key_size, struct Cache **cache_out);

// 1 if `key` is cached (and its value in `value_out`), 0 otherwise.
int cache_get(struct Cache *cache, void *key, int *value_out);

// A key already cached keeps its place in the eviction order.
void cache_put(struct Cache *cache, void *key, int value);

#endif //_CACHE_H_INCLUDED_
