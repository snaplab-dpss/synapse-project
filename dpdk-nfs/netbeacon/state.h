#ifndef _STATE_H_INCLUDED_
#define _STATE_H_INCLUDED_

#include "lib/state/vector.h"
#include "lib/state/cache.h"
#include "lib/state/decision-tree.h"

#include "config.h"

#define NUM_PACKET_FEATURES NUM_MODEL_FEATURES
#define NUM_FLOW_FEATURES NUM_MODEL_FEATURES

struct State {
  struct DecisionTree *flow_size_model;
  struct DecisionTree *packet_model;
  struct DecisionTree *flow_models[MAX_FLOW_MODELS];
  uint32_t flow_model_packets[MAX_FLOW_MODELS];
  uint32_t flow_model_shifts[MAX_FLOW_MODELS]; // log2 of flow_model_packets
  uint32_t num_flow_models;

  // Flow slots, indexed by the low bits of the flow's hash. Times are in ticks.
  struct Vector *owners;  // the owning flow's hash
  struct Vector *classes; // final above FINAL_CLASS
  struct Vector *last_packets;
  struct Vector *packets;
  struct Vector *bytes;
  struct Vector *min_lengths;
  struct Vector *max_lengths;
  struct Vector *bin3_packets;
  struct Vector *bin5_packets; // 8 bits, wraps
  struct Vector *squares;
  struct Vector *min_gaps;
  struct Vector *remembered;

  // Final classes of finished flows, so they outlive their slot.
  struct Cache *finished;

  uint32_t slots;
  uint32_t idle_timeout;
};

struct State *alloc_state();

#endif //_STATE_H_INCLUDED_
