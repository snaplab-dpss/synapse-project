#ifdef KLEE_VERIFICATION
#include <klee/klee.h>

#include "loop.h"

#include "lib/models/util/time-control.h"
#include "lib/models/state/vector-control.h"

void loop_reset(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets, struct Vector **bytes,
                struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets, struct Vector **bin5_packets,
                struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered, unsigned int lcore_id, time_ns_t *time) {
  vector_reset(*owners);
  vector_reset(*classes);
  vector_reset(*last_packets);
  vector_reset(*packets);
  vector_reset(*bytes);
  vector_reset(*min_lengths);
  vector_reset(*max_lengths);
  vector_reset(*bin3_packets);
  vector_reset(*bin5_packets);
  vector_reset(*squares);
  vector_reset(*min_gaps);
  vector_reset(*remembered);
  *time = restart_time();
}

void loop_invariant_consume(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets,
                            struct Vector **bytes, struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets,
                            struct Vector **bin5_packets, struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered,
                            unsigned int lcore_id, time_ns_t time) {
  klee_trace_ret();
  klee_trace_param_ptr(owners, sizeof(struct Vector *), "owners");
  klee_trace_param_ptr(classes, sizeof(struct Vector *), "classes");
  klee_trace_param_ptr(last_packets, sizeof(struct Vector *), "last_packets");
  klee_trace_param_ptr(packets, sizeof(struct Vector *), "packets");
  klee_trace_param_ptr(bytes, sizeof(struct Vector *), "bytes");
  klee_trace_param_ptr(min_lengths, sizeof(struct Vector *), "min_lengths");
  klee_trace_param_ptr(max_lengths, sizeof(struct Vector *), "max_lengths");
  klee_trace_param_ptr(bin3_packets, sizeof(struct Vector *), "bin3_packets");
  klee_trace_param_ptr(bin5_packets, sizeof(struct Vector *), "bin5_packets");
  klee_trace_param_ptr(squares, sizeof(struct Vector *), "squares");
  klee_trace_param_ptr(min_gaps, sizeof(struct Vector *), "min_gaps");
  klee_trace_param_ptr(remembered, sizeof(struct Vector *), "remembered");
  klee_trace_param_i32(lcore_id, "lcore_id");
  klee_trace_param_i64(time, "time");
}

void loop_invariant_produce(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets,
                            struct Vector **bytes, struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets,
                            struct Vector **bin5_packets, struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered,
                            unsigned int *lcore_id, time_ns_t *time) {
  klee_trace_ret();
  klee_trace_param_ptr(owners, sizeof(struct Vector *), "owners");
  klee_trace_param_ptr(classes, sizeof(struct Vector *), "classes");
  klee_trace_param_ptr(last_packets, sizeof(struct Vector *), "last_packets");
  klee_trace_param_ptr(packets, sizeof(struct Vector *), "packets");
  klee_trace_param_ptr(bytes, sizeof(struct Vector *), "bytes");
  klee_trace_param_ptr(min_lengths, sizeof(struct Vector *), "min_lengths");
  klee_trace_param_ptr(max_lengths, sizeof(struct Vector *), "max_lengths");
  klee_trace_param_ptr(bin3_packets, sizeof(struct Vector *), "bin3_packets");
  klee_trace_param_ptr(bin5_packets, sizeof(struct Vector *), "bin5_packets");
  klee_trace_param_ptr(squares, sizeof(struct Vector *), "squares");
  klee_trace_param_ptr(min_gaps, sizeof(struct Vector *), "min_gaps");
  klee_trace_param_ptr(remembered, sizeof(struct Vector *), "remembered");
  klee_trace_param_ptr(lcore_id, sizeof(unsigned int), "lcore_id");
  klee_trace_param_ptr(time, sizeof(time_ns_t), "time");
}

void loop_iteration_border(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets,
                           struct Vector **bytes, struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets,
                           struct Vector **bin5_packets, struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered,
                           unsigned int lcore_id, time_ns_t time) {
  loop_invariant_consume(owners, classes, last_packets, packets, bytes, min_lengths, max_lengths, bin3_packets, bin5_packets, squares, min_gaps,
                         remembered, lcore_id, time);
  loop_reset(owners, classes, last_packets, packets, bytes, min_lengths, max_lengths, bin3_packets, bin5_packets, squares, min_gaps, remembered,
             lcore_id, &time);
  loop_invariant_produce(owners, classes, last_packets, packets, bytes, min_lengths, max_lengths, bin3_packets, bin5_packets, squares, min_gaps,
                         remembered, &lcore_id, &time);
}

#endif // KLEE_VERIFICATION
