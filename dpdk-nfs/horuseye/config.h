#pragma once

#include <stddef.h>
#include <stdint.h>

#include "nf.h"

#include "shape.h"

struct nf_config {
  uint32_t slots;         // per bucket, a power of two
  uint64_t burst_timeout; // microseconds

  // The whitelist: a burst is normal if its shape starts with one of these prefixes.
  struct {
    struct BurstShape *shape;
    uint8_t *prefixlen;
    size_t n;
  } normal;
};
