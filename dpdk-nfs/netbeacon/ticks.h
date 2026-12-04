#ifndef _TICKS_H_INCLUDED_
#define _TICKS_H_INCLUDED_

#include <stdint.h>

#include "lib/util/time.h"

// Ticks of 1024 ns, the unit the flow models measure gaps in; 32 bits wrap after 73 minutes.
#define TICK_BITS 10

static inline uint32_t ticks(time_ns_t time) { return (uint32_t)((uint64_t)time >> TICK_BITS); }

#endif //_TICKS_H_INCLUDED_
