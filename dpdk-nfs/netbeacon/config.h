#pragma once

#include <stddef.h>
#include <stdint.h>

#include "nf.h"

#define MAX_FLOW_MODELS 16

#define NUM_MODEL_FEATURES 7

struct model_config {
  const char *file;
  uint32_t capacity;                     // nodes
  uint32_t max_bins[NUM_MODEL_FEATURES]; // intervals each feature may be cut into
};

struct nf_config {
  uint32_t slots;        // a power of two
  uint64_t idle_timeout; // microseconds
  uint32_t finished_flows;

  struct model_config flow_size_model;
  struct model_config packet_model;

  // Each used when a flow reaches its packet count.
  struct {
    uint32_t packets[MAX_FLOW_MODELS];
    struct model_config models[MAX_FLOW_MODELS];
    size_t n;
  } flow_models;
};
