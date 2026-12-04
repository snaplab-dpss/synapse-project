#include "decision-tree.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct decision_tree_node {
  bool is_leaf;
  int value;
  uint32_t feature;
  uint32_t threshold;
  uint32_t left;
  uint32_t right;
};

// The distinct thresholds a feature is tested against, in no particular order.
struct decision_tree_feature {
  uint32_t *thresholds;
  uint32_t num_thresholds;
  uint32_t max_thresholds;
};

struct DecisionTree {
  struct decision_tree_node *nodes;
  struct decision_tree_feature *features;
  uint32_t capacity;
  uint32_t num_nodes;
  uint32_t num_features;
};

static void make_leaf(struct decision_tree_node *node) {
  node->is_leaf = true;
  node->value   = 0;
}

static void free_tree(struct DecisionTree *tree) {
  if (tree->features != NULL) {
    for (uint32_t i = 0; i < tree->num_features; i++) {
      free(tree->features[i].thresholds);
    }
  }
  free(tree->features);
  free(tree->nodes);
  free(tree);
}

int decision_tree_allocate(uint32_t capacity, uint32_t num_features, const uint32_t *max_bins, struct DecisionTree **tree_out) {
  if (capacity == 0 || num_features == 0) {
    return 0;
  }
  for (uint32_t i = 0; i < num_features; i++) {
    if (max_bins[i] == 0) {
      return 0;
    }
  }

  struct DecisionTree *tree = (struct DecisionTree *)malloc(sizeof(struct DecisionTree));
  if (tree == NULL) {
    return 0;
  }

  tree->num_features = num_features;
  tree->nodes        = (struct decision_tree_node *)malloc(sizeof(struct decision_tree_node) * capacity);
  tree->features     = (struct decision_tree_feature *)calloc(num_features, sizeof(struct decision_tree_feature));
  if (tree->nodes == NULL || tree->features == NULL) {
    free_tree(tree);
    return 0;
  }

  for (uint32_t i = 0; i < num_features; i++) {
    struct decision_tree_feature *feature = &tree->features[i];
    feature->max_thresholds               = max_bins[i] - 1;
    feature->num_thresholds               = 0;
    // A feature with one bin has no threshold; its array still holds one, so that it is never empty.
    feature->thresholds = (uint32_t *)malloc(sizeof(uint32_t) * (feature->max_thresholds + 1));
    if (feature->thresholds == NULL) {
      free_tree(tree);
      return 0;
    }
  }

  tree->capacity  = capacity;
  tree->num_nodes = 1;
  make_leaf(&tree->nodes[0]);

  *tree_out = tree;
  return 1;
}

static bool is_leaf(struct DecisionTree *tree, uint32_t node) { return node < tree->num_nodes && tree->nodes[node].is_leaf; }

// Makes `threshold` one of the feature's, unless that is one too many.
static bool add_threshold(struct decision_tree_feature *feature, uint32_t threshold) {
  for (uint32_t i = 0; i < feature->num_thresholds; i++) {
    if (feature->thresholds[i] == threshold) {
      return true;
    }
  }
  if (feature->num_thresholds == feature->max_thresholds) {
    return false;
  }
  feature->thresholds[feature->num_thresholds++] = threshold;
  return true;
}

int decision_tree_split(struct DecisionTree *tree, uint32_t leaf, uint32_t feature, uint32_t threshold, uint32_t *left_out, uint32_t *right_out) {
  if (!is_leaf(tree, leaf) || feature >= tree->num_features || tree->capacity - tree->num_nodes < 2) {
    return 0;
  }
  if (!add_threshold(&tree->features[feature], threshold)) {
    return 0;
  }

  uint32_t left  = tree->num_nodes;
  uint32_t right = tree->num_nodes + 1;
  tree->num_nodes += 2;
  make_leaf(&tree->nodes[left]);
  make_leaf(&tree->nodes[right]);

  struct decision_tree_node *node = &tree->nodes[leaf];
  node->is_leaf                   = false;
  node->feature                   = feature;
  node->threshold                 = threshold;
  node->left                      = left;
  node->right                     = right;

  *left_out  = left;
  *right_out = right;
  return 1;
}

int decision_tree_set_value(struct DecisionTree *tree, uint32_t leaf, int value) {
  if (!is_leaf(tree, leaf)) {
    return 0;
  }
  tree->nodes[leaf].value = value;
  return 1;
}

uint32_t decision_tree_num_nodes(struct DecisionTree *tree) { return tree->num_nodes; }

int decision_tree_is_leaf(struct DecisionTree *tree, uint32_t node) { return is_leaf(tree, node); }

int decision_tree_get_split(struct DecisionTree *tree, uint32_t node, uint32_t *feature_out, uint32_t *threshold_out, uint32_t *left_out,
                            uint32_t *right_out) {
  if (node >= tree->num_nodes || tree->nodes[node].is_leaf) {
    return 0;
  }
  *feature_out   = tree->nodes[node].feature;
  *threshold_out = tree->nodes[node].threshold;
  *left_out      = tree->nodes[node].left;
  *right_out     = tree->nodes[node].right;
  return 1;
}

int decision_tree_get_value(struct DecisionTree *tree, uint32_t leaf, int *value_out) {
  if (!is_leaf(tree, leaf)) {
    return 0;
  }
  *value_out = tree->nodes[leaf].value;
  return 1;
}

int decision_tree_from_file(struct DecisionTree *tree, const char *fname) {
  FILE *file = fopen(fname, "r");
  if (file == NULL) {
    fprintf(stderr, "decision tree: cannot open %s\n", fname);
    return 0;
  }

  int ok = 1;
  char line[128];
  for (unsigned line_number = 1; ok && fgets(line, sizeof(line), file) != NULL; line_number++) {
    uint32_t leaf, feature, threshold, left, right;
    int value;
    char trailing;

    if (sscanf(line, "split %u %u %u %c", &leaf, &feature, &threshold, &trailing) == 3) {
      ok = decision_tree_split(tree, leaf, feature, threshold, &left, &right);
    } else if (sscanf(line, "value %u %d %c", &leaf, &value, &trailing) == 2) {
      ok = decision_tree_set_value(tree, leaf, value);
    } else if (line[strspn(line, " \t\r\n")] != '\0') {
      ok = 0;
    }

    if (!ok) {
      fprintf(stderr, "decision tree: %s:%u: %s", fname, line_number, line);
    }
  }

  fclose(file);
  return ok;
}

int decision_tree_predict(struct DecisionTree *tree, const uint32_t *features) {
  const struct decision_tree_node *node = &tree->nodes[0];
  while (!node->is_leaf) {
    node = &tree->nodes[features[node->feature] <= node->threshold ? node->left : node->right];
  }
  return node->value;
}
