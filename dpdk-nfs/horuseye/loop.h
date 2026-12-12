#ifndef _LOOP_H_INCLUDED_
#define _LOOP_H_INCLUDED_

#include "lib/state/vector.h"
#include "lib/util/time.h"

void loop_invariant_consume(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int lcore_id, time_ns_t time);

void loop_invariant_produce(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int *lcore_id, time_ns_t *time);

void loop_iteration_border(struct Vector **holders, struct Vector **packets_1, struct Vector **bytes_1, struct Vector **last_packets_2, struct Vector **packets_2, struct Vector **bytes_2, unsigned int lcore_id, time_ns_t time);

#endif //_LOOP_H_INCLUDED_
