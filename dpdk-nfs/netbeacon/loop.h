#ifndef _LOOP_H_INCLUDED_
#define _LOOP_H_INCLUDED_

#include "lib/state/vector.h"
#include "lib/util/time.h"

void loop_invariant_consume(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets,
                            struct Vector **bytes, struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets,
                            struct Vector **bin5_packets, struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered,
                            unsigned int lcore_id, time_ns_t time);

void loop_invariant_produce(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets,
                            struct Vector **bytes, struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets,
                            struct Vector **bin5_packets, struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered,
                            unsigned int *lcore_id, time_ns_t *time);

void loop_iteration_border(struct Vector **owners, struct Vector **classes, struct Vector **last_packets, struct Vector **packets,
                           struct Vector **bytes, struct Vector **min_lengths, struct Vector **max_lengths, struct Vector **bin3_packets,
                           struct Vector **bin5_packets, struct Vector **squares, struct Vector **min_gaps, struct Vector **remembered,
                           unsigned int lcore_id, time_ns_t time);

#endif //_LOOP_H_INCLUDED_
