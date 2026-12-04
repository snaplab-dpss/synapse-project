#ifndef _DECISION_TREE_H_INCLUDED_
#define _DECISION_TREE_H_INCLUDED_

#include <stdint.h>

// A binary decision tree over uint32_t features, grown by splitting leaves from a single leaf
// (node 0). max_bins[i] bounds the intervals feature i may be cut into, i.e. its distinct
// thresholds plus one.
struct DecisionTree;

int decision_tree_allocate(uint32_t capacity, uint32_t num_features, const uint32_t *max_bins, struct DecisionTree **tree_out);

// An input goes left if features[feature] <= threshold.
int decision_tree_split(struct DecisionTree *tree, uint32_t leaf, uint32_t feature, uint32_t threshold, uint32_t *left_out, uint32_t *right_out);

int decision_tree_set_value(struct DecisionTree *tree, uint32_t leaf, int value);

// One step per line, `split <leaf> <feature> <threshold>` or `value <leaf> <value>`; a split's
// leaves take the next two node numbers, left first.
int decision_tree_from_file(struct DecisionTree *tree, const char *fname);

uint32_t decision_tree_num_nodes(struct DecisionTree *tree);
int decision_tree_is_leaf(struct DecisionTree *tree, uint32_t node);
int decision_tree_get_split(struct DecisionTree *tree, uint32_t node, uint32_t *feature_out, uint32_t *threshold_out, uint32_t *left_out,
                            uint32_t *right_out);
int decision_tree_get_value(struct DecisionTree *tree, uint32_t leaf, int *value_out);
int decision_tree_predict(struct DecisionTree *tree, const uint32_t *features);

#endif //_DECISION_TREE_H_INCLUDED_
