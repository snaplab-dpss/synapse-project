#include "cache.h"

#include <stdlib.h>
#include <string.h>

#include "map.h"

// The entries sit in a ring in the order they were put; the map finds a key's place in it.
struct Cache {
  struct Map *places;
  uint8_t *keys;
  int *values;
  uint32_t capacity;
  uint32_t key_size;
  uint32_t oldest;
  uint32_t size;
};

static uint32_t next_power_of_two(uint32_t x) {
  uint32_t power = 1;
  while (power < x) {
    power <<= 1;
  }
  return power;
}

int cache_allocate(uint32_t capacity, uint32_t key_size, struct Cache **cache_out) {
  if (capacity == 0 || key_size == 0) {
    return 0;
  }

  struct Cache *cache = (struct Cache *)malloc(sizeof(struct Cache));
  if (cache == NULL) {
    return 0;
  }

  cache->places = NULL;
  cache->keys   = (uint8_t *)malloc((size_t)capacity * key_size);
  cache->values = (int *)malloc(sizeof(int) * capacity);
  if (cache->keys == NULL || cache->values == NULL || map_allocate(next_power_of_two(capacity), key_size, &cache->places) == 0) {
    free(cache->keys);
    free(cache->values);
    free(cache);
    return 0;
  }

  cache->capacity = capacity;
  cache->key_size = key_size;
  cache->oldest   = 0;
  cache->size     = 0;

  *cache_out = cache;
  return 1;
}

static uint8_t *key_at(struct Cache *cache, uint32_t place) { return cache->keys + (size_t)place * cache->key_size; }

int cache_get(struct Cache *cache, void *key, int *value_out) {
  int place;
  if (map_get(cache->places, key, &place) == 0) {
    return 0;
  }
  *value_out = cache->values[place];
  return 1;
}

void cache_put(struct Cache *cache, void *key, int value) {
  int place;
  if (map_get(cache->places, key, &place)) {
    cache->values[place] = value;
    return;
  }

  if (cache->size == cache->capacity) {
    void *trash;
    map_erase(cache->places, key_at(cache, cache->oldest), &trash);
    place         = cache->oldest;
    cache->oldest = (cache->oldest + 1) % cache->capacity;
  } else {
    place = (cache->oldest + cache->size) % cache->capacity;
    cache->size++;
  }

  memcpy(key_at(cache, place), key, cache->key_size);
  cache->values[place] = value;
  map_put(cache->places, key_at(cache, place), place);
}
