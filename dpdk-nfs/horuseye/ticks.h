#ifndef _TICKS_H_INCLUDED_
#define _TICKS_H_INCLUDED_

#include <stdint.h>

#include "lib/util/time.h"

// Ticks of 65,536 ns: 32 bits of them wrap after 3 days.
#define TICK_BITS 16

static inline uint32_t ticks(time_ns_t time) { return (uint32_t)((uint64_t)time >> TICK_BITS); }

#endif //_TICKS_H_INCLUDED_
