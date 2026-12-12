#ifndef _STATE_H_INCLUDED_
#define _STATE_H_INCLUDED_

#include "lib/state/vector.h"
#include "lib/state/lpm.h"

#include "config.h"

struct State {
  // First bucket, indexed by the low bits of the flow's hash. Times are in ticks.
  struct Vector *holders;
  struct Vector *packets_1;
  struct Vector *bytes_1;

  // Second bucket, indexed by the high bits: for flows whose first slot another flow holds.
  struct Vector *last_packets_2;
  struct Vector *packets_2;
  struct Vector *bytes_2;

  // The shapes of normal bursts, once per bucket: each judges its own bursts.
  struct LPM *whitelist_1;
  struct LPM *whitelist_2;

  uint32_t slots;
  uint32_t burst_timeout; // ticks
};

struct State *alloc_state();

#endif //_STATE_H_INCLUDED_
