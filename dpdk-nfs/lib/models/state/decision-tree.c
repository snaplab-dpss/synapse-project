#include "klee/klee.h"
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "lib/state/decision-tree.h"

struct DecisionTree {
  uint32_t capacity;
  uint32_t num_features;
  uint32_t *max_bins;
};

int decision_tree_allocate(uint32_t capacity, uint32_t num_features, const uint32_t *max_bins, struct DecisionTree **tree_out) {
  klee_trace_ret();
  klee_trace_param_u32(capacity, "capacity");
  klee_trace_param_u32(num_features, "num_features");
  // The bins themselves, not just where they live: they are part of what the tree is.
  klee_trace_param_ptr((void *)max_bins, num_features * sizeof(uint32_t), "max_bins");
  klee_trace_param_ptr(tree_out, sizeof(struct DecisionTree *), "tree_out");

  int allocation_succeeded = klee_int("decision_tree_alloc_success");
  if (allocation_succeeded) {
    *tree_out                 = malloc(sizeof(struct DecisionTree));
    (**tree_out).capacity     = capacity;
    (**tree_out).num_features = num_features;
    (**tree_out).max_bins     = malloc(num_features * sizeof(uint32_t));
    memcpy((**tree_out).max_bins, max_bins, num_features * sizeof(uint32_t));
  }

  return allocation_succeeded;
}

int decision_tree_split(struct DecisionTree *tree, uint32_t leaf, uint32_t feature, uint32_t threshold, uint32_t *left_out, uint32_t *right_out) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)tree, "tree");
  klee_trace_param_u32(leaf, "leaf");
  klee_trace_param_u32(feature, "feature");
  klee_trace_param_u32(threshold, "threshold");
  klee_trace_param_ptr(left_out, sizeof(uint32_t), "left_out");
  klee_trace_param_ptr(right_out, sizeof(uint32_t), "right_out");

  klee_assert(tree != NULL);

  int split = klee_int("decision_tree_split_success");
  if (split) {
    *left_out  = klee_int("decision_tree_left");
    *right_out = klee_int("decision_tree_right");
  }

  return split;
}

int decision_tree_set_value(struct DecisionTree *tree, uint32_t leaf, int value) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)tree, "tree");
  klee_trace_param_u32(leaf, "leaf");
  klee_trace_param_i32(value, "value");

  klee_assert(tree != NULL);

  return klee_int("decision_tree_set_value_success");
}

static const char *skip_spaces(const char *c, const char *end) {
  while (c < end && (*c == ' ' || *c == '\t' || *c == '\r')) {
    c++;
  }
  return c;
}

static const char *read_number(const char *c, const char *end, uint32_t *number) {
  c = skip_spaces(c, end);
  klee_assert(c < end && *c >= '0' && *c <= '9');
  *number = 0;
  while (c < end && *c >= '0' && *c <= '9') {
    *number = *number * 10 + (uint32_t)(*c - '0');
    c++;
  }
  return c;
}

// Adds `threshold` to the feature's distinct thresholds, kept sorted in `slots`.
static void add_threshold(uint32_t *slots, uint32_t *count, uint32_t max_thresholds, uint32_t threshold) {
  uint32_t at = 0;
  while (at < *count && slots[at] < threshold) {
    at++;
  }
  if (at < *count && slots[at] == threshold) {
    return;
  }
  klee_assert(*count < max_thresholds && "The tree file has more bins than the tree was allocated with");
  for (uint32_t i = *count; i > at; i--) {
    slots[i] = slots[i - 1];
  }
  slots[at] = threshold;
  (*count)++;
}

// The file is the NF's configuration, so the model reads it (klee_read_file) and traces what the
// loaded tree holds: each feature's sorted thresholds (max_bins[i] - 1 slots per feature, unused
// ones 0), the node count, and the least and greatest leaf value.
int decision_tree_from_file(struct DecisionTree *tree, const char *fname) {
  klee_assert(tree != NULL);

  const size_t size = klee_file_size(fname);
  char *contents    = malloc(size > 0 ? size : 1);
  klee_read_file(fname, contents, size);

  uint32_t *offsets    = malloc(tree->num_features * sizeof(uint32_t));
  uint32_t total_slots = 0;
  for (uint32_t i = 0; i < tree->num_features; i++) {
    offsets[i] = total_slots;
    total_slots += tree->max_bins[i] - 1;
  }
  // At least one slot: a traced buffer cannot be empty.
  uint32_t *thresholds     = calloc(total_slots > 0 ? total_slots : 1, sizeof(uint32_t));
  uint32_t *num_thresholds = calloc(tree->num_features, sizeof(uint32_t));
  uint32_t nodes           = 1;
  int32_t min_value        = 0;
  int32_t max_value        = 0;

  const char *end = contents + size;
  for (const char *line = contents; line < end;) {
    const char *line_end = memchr(line, '\n', (size_t)(end - line));
    if (line_end == NULL) {
      line_end = end;
    }
    const char *c = skip_spaces(line, line_end);
    if (line_end - c >= 6 && memcmp(c, "split ", 6) == 0) {
      uint32_t leaf, feature, threshold;
      c = read_number(c + 6, line_end, &leaf);
      c = read_number(c, line_end, &feature);
      c = read_number(c, line_end, &threshold);
      klee_assert(skip_spaces(c, line_end) == line_end);
      klee_assert(feature < tree->num_features);
      add_threshold(&thresholds[offsets[feature]], &num_thresholds[feature], tree->max_bins[feature] - 1, threshold);
      nodes += 2;
    } else if (line_end - c >= 6 && memcmp(c, "value ", 6) == 0) {
      uint32_t leaf, magnitude;
      c                   = read_number(c + 6, line_end, &leaf);
      c                   = skip_spaces(c, line_end);
      const bool negative = c < line_end && *c == '-';
      c                   = read_number(negative ? c + 1 : c, line_end, &magnitude);
      const int32_t value = negative ? -(int32_t)magnitude : (int32_t)magnitude;
      klee_assert(skip_spaces(c, line_end) == line_end);
      min_value = value < min_value ? value : min_value;
      max_value = value > max_value ? value : max_value;
    } else {
      klee_assert(c == line_end && "A tree file holds splits and values");
    }
    line = line_end + 1;
  }
  klee_assert(nodes <= tree->capacity && "The tree file has more nodes than the tree was allocated with");

  klee_trace_ret();
  klee_trace_param_u64((uint64_t)tree, "tree");
  klee_trace_param_ptr((void *)fname, strlen(fname), "fname");
  klee_trace_param_u32(nodes, "nodes");
  klee_trace_param_i32(min_value, "min_value");
  klee_trace_param_i32(max_value, "max_value");
  klee_trace_param_ptr(num_thresholds, tree->num_features * sizeof(uint32_t), "num_thresholds");
  klee_trace_param_ptr(thresholds, (total_slots > 0 ? total_slots : 1) * sizeof(uint32_t), "thresholds");

  return klee_int("decision_tree_load_success");
}

int decision_tree_predict(struct DecisionTree *tree, const uint32_t *features) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)tree, "tree");
  // The features themselves, not just where they live: the prediction is a function of them.
  klee_trace_param_ptr((void *)features, tree->num_features * sizeof(uint32_t), "features");

  klee_assert(tree != NULL);

  return klee_int("decision_tree_prediction");
}
