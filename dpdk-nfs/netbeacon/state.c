#include "state.h"
#include "flow.h"
#include "loop.h"
#include "ticks.h"

#include <stdlib.h>

#include "lib/util/boilerplate.h"

#ifdef KLEE_VERIFICATION
#include "lib/models/state/vector-control.h"
#endif // KLEE_VERIFICATION

extern struct nf_config config;

struct State *allocated_nf_state = NULL;

static struct DecisionTree *load_model(const struct model_config *from) {
  struct DecisionTree *model = NULL;
  if (decision_tree_allocate(from->capacity, NUM_MODEL_FEATURES, from->max_bins, &model) == 0) {
    return NULL;
  }
  if (decision_tree_from_file(model, from->file) == 0) {
    return NULL;
  }
  return model;
}

static uint32_t log2_of(uint32_t power_of_two) {
  uint32_t log = 0;
  while ((1u << log) < power_of_two) {
    log++;
  }
  return log;
}

struct State *alloc_state() {
  if (allocated_nf_state != NULL)
    return allocated_nf_state;

  struct State *ret = malloc(sizeof(struct State));
  if (ret == NULL)
    return NULL;

  ret->slots        = config.slots;
  ret->idle_timeout = ticks(config.idle_timeout * 1000);

  ret->flow_size_model = load_model(&config.flow_size_model);
  if (ret->flow_size_model == NULL)
    return NULL;

  ret->packet_model = load_model(&config.packet_model);
  if (ret->packet_model == NULL)
    return NULL;

  ret->num_flow_models = config.flow_models.n;
  for (uint32_t i = 0; i < ret->num_flow_models; i++) {
    ret->flow_model_packets[i] = config.flow_models.packets[i];
    ret->flow_model_shifts[i]  = log2_of(config.flow_models.packets[i]);
    ret->flow_models[i]        = load_model(&config.flow_models.models[i]);
    if (ret->flow_models[i] == NULL)
      return NULL;
  }

  ret->owners = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->owners)) == 0)
    return NULL;

  ret->classes = NULL;
  if (vector_allocate(sizeof(uint8_t), config.slots, &(ret->classes)) == 0)
    return NULL;

  ret->last_packets = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->last_packets)) == 0)
    return NULL;

  ret->packets = NULL;
  if (vector_allocate(sizeof(uint16_t), config.slots, &(ret->packets)) == 0)
    return NULL;

  ret->bytes = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->bytes)) == 0)
    return NULL;

  ret->min_lengths = NULL;
  if (vector_allocate(sizeof(uint16_t), config.slots, &(ret->min_lengths)) == 0)
    return NULL;

  ret->max_lengths = NULL;
  if (vector_allocate(sizeof(uint16_t), config.slots, &(ret->max_lengths)) == 0)
    return NULL;

  ret->bin3_packets = NULL;
  if (vector_allocate(sizeof(uint16_t), config.slots, &(ret->bin3_packets)) == 0)
    return NULL;

  ret->bin5_packets = NULL;
  if (vector_allocate(sizeof(uint8_t), config.slots, &(ret->bin5_packets)) == 0)
    return NULL;

  ret->squares = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->squares)) == 0)
    return NULL;

  ret->min_gaps = NULL;
  if (vector_allocate(sizeof(uint32_t), config.slots, &(ret->min_gaps)) == 0)
    return NULL;

  ret->remembered = NULL;
  if (vector_allocate(sizeof(uint8_t), config.slots, &(ret->remembered)) == 0)
    return NULL;

  ret->finished = NULL;
  // A finished flow takes two entries, one per direction.
  if (cache_allocate(2 * config.finished_flows, sizeof(struct Flow), &(ret->finished)) == 0)
    return NULL;

#ifdef KLEE_VERIFICATION
  vector_set_layout(ret->owners, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->classes, NULL, 0, NULL, 0, "uint8_t");
  vector_set_layout(ret->last_packets, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->packets, NULL, 0, NULL, 0, "uint16_t");
  vector_set_layout(ret->bytes, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->min_lengths, NULL, 0, NULL, 0, "uint16_t");
  vector_set_layout(ret->max_lengths, NULL, 0, NULL, 0, "uint16_t");
  vector_set_layout(ret->bin3_packets, NULL, 0, NULL, 0, "uint16_t");
  vector_set_layout(ret->bin5_packets, NULL, 0, NULL, 0, "uint8_t");
  vector_set_layout(ret->squares, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->min_gaps, NULL, 0, NULL, 0, "uint32_t");
  vector_set_layout(ret->remembered, NULL, 0, NULL, 0, "uint8_t");
#endif // KLEE_VERIFICATION

  allocated_nf_state = ret;
  return ret;
}

#ifdef KLEE_VERIFICATION
void nf_loop_iteration_border(unsigned lcore_id, time_ns_t time) {
  loop_iteration_border(&allocated_nf_state->owners, &allocated_nf_state->classes, &allocated_nf_state->last_packets, &allocated_nf_state->packets,
                        &allocated_nf_state->bytes, &allocated_nf_state->min_lengths, &allocated_nf_state->max_lengths,
                        &allocated_nf_state->bin3_packets, &allocated_nf_state->bin5_packets, &allocated_nf_state->squares,
                        &allocated_nf_state->min_gaps, &allocated_nf_state->remembered, lcore_id, time);
}
#endif // KLEE_VERIFICATION
