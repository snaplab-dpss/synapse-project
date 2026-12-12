#include "state.h"
#include "loop.h"
#include "ticks.h"
#include "holder.h"

#include <stdlib.h>

#include "lib/util/boilerplate.h"

#ifdef KLEE_VERIFICATION
#include "lib/models/state/vector-control.h"
#endif // KLEE_VERIFICATION

extern struct nf_config config;

struct State *allocated_nf_state = NULL;

struct State *alloc_state() {
  if (allocated_nf_state != NULL)
    return allocated_nf_state;

  struct State *ret = malloc(sizeof(struct State));
  if (ret == NULL)
    return NULL;

  ret->slots           = config.slots;
  ret->burst_timeout   = ticks(config.burst_timeout * 1000);

  ret->holders = NULL;
  if (vector_allocate(sizeof(struct Holder), config.slots, &(ret->holders)) == 0)
    return NULL;

  ret->packets_1 = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->packets_1)) == 0)
    return NULL;

  ret->bytes_1 = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->bytes_1)) == 0)
    return NULL;

  ret->last_packets_2 = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->last_packets_2)) == 0)
    return NULL;

  ret->packets_2 = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->packets_2)) == 0)
    return NULL;

  ret->bytes_2 = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->bytes_2)) == 0)
    return NULL;

#ifdef KLEE_VERIFICATION
  vector_set_layout(ret->holders, holder_descrs, sizeof(holder_descrs) / sizeof(holder_descrs[0]), holder_nests,
                    sizeof(holder_nests) / sizeof(holder_nests[0]), "Holder");
  vector_set_layout(ret->packets_1, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->bytes_1, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->last_packets_2, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->packets_2, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->bytes_2, NULL, 0, NULL, 0, "uint32_t");
#endif // KLEE_VERIFICATION

  ret->whitelist_1 = NULL;
  if (lpm_allocate(config.normal.n > 0 ? config.normal.n : 1, sizeof(struct BurstShape), &(ret->whitelist_1)) == 0)
    return NULL;

  ret->whitelist_2 = NULL;
  if (lpm_allocate(config.normal.n > 0 ? config.normal.n : 1, sizeof(struct BurstShape), &(ret->whitelist_2)) == 0)
    return NULL;

  for (size_t i = 0; i < config.normal.n; i++) {
    lpm_update(ret->whitelist_1, &config.normal.shape[i], config.normal.prefixlen[i], 1);
    lpm_update(ret->whitelist_2, &config.normal.shape[i], config.normal.prefixlen[i], 1);
  }

  allocated_nf_state = ret;
  return ret;
}

#ifdef KLEE_VERIFICATION
void nf_loop_iteration_border(unsigned lcore_id, time_ns_t time) {
  loop_iteration_border(&allocated_nf_state->holders, &allocated_nf_state->packets_1,
                        &allocated_nf_state->bytes_1, &allocated_nf_state->last_packets_2, &allocated_nf_state->packets_2,
                        &allocated_nf_state->bytes_2, lcore_id, time);
}
#endif // KLEE_VERIFICATION
