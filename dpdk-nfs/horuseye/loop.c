#ifdef KLEE_VERIFICATION
#include <klee/klee.h>

#include "loop.h"

#include "lib/models/util/time-control.h"
#include "lib/models/state/vector-control.h"

void loop_reset(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int lcore_id, time_ns_t *time) {
  vector_reset(*holders);
  vector_reset(*packets_1);
  vector_reset(*bytes_1);
  vector_reset(*last_packets_2);
  vector_reset(*packets_2);
  vector_reset(*bytes_2);
  *time = restart_time();
}

void loop_invariant_consume(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int lcore_id, time_ns_t time) {
  klee_trace_ret();
  klee_trace_param_ptr(holders, sizeof(struct Vector *), "holders");
  klee_trace_param_ptr(packets_1, sizeof(struct Vector *), "packets_1");
  klee_trace_param_ptr(bytes_1, sizeof(struct Vector *), "bytes_1");
  klee_trace_param_ptr(last_packets_2, sizeof(struct Vector *), "last_packets_2");
  klee_trace_param_ptr(packets_2, sizeof(struct Vector *), "packets_2");
  klee_trace_param_ptr(bytes_2, sizeof(struct Vector *), "bytes_2");
  klee_trace_param_i32(lcore_id, "lcore_id");
  klee_trace_param_i64(time, "time");
}

void loop_invariant_produce(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int *lcore_id, time_ns_t *time) {
  klee_trace_ret();
  klee_trace_param_ptr(holders, sizeof(struct Vector *), "holders");
  klee_trace_param_ptr(packets_1, sizeof(struct Vector *), "packets_1");
  klee_trace_param_ptr(bytes_1, sizeof(struct Vector *), "bytes_1");
  klee_trace_param_ptr(last_packets_2, sizeof(struct Vector *), "last_packets_2");
  klee_trace_param_ptr(packets_2, sizeof(struct Vector *), "packets_2");
  klee_trace_param_ptr(bytes_2, sizeof(struct Vector *), "bytes_2");
  klee_trace_param_ptr(lcore_id, sizeof(unsigned int), "lcore_id");
  klee_trace_param_ptr(time, sizeof(time_ns_t), "time");
}

void loop_iteration_border(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int lcore_id, time_ns_t time) {
  loop_invariant_consume(holders, packets_1, bytes_1, last_packets_2, packets_2, bytes_2, lcore_id, time);
  loop_reset(holders, packets_1, bytes_1, last_packets_2, packets_2, bytes_2, lcore_id, &time);
  loop_invariant_produce(holders, packets_1, bytes_1, last_packets_2, packets_2, bytes_2, &lcore_id, &time);
}

#endif // KLEE_VERIFICATION
