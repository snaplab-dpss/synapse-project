#ifndef _SHAPE_H_INCLUDED_
#define _SHAPE_H_INCLUDED_

#include <stdint.h>

#include "lib/util/boilerplate.h"

// What a burst is judged by, in the order the whitelist's prefixes read it: the protocol and the
// packet count in full, then the leading bits of the total length (both numbers big-endian).
struct BurstShape {
  uint8_t protocol;
  uint32_t packets;
  uint32_t bytes;
} __attribute__((packed));

// A prefix covers the protocol, the packet count, and this many bits of the total length.
#define SHAPE_LENGTH_BITS 32
#define SHAPE_BITS_BEFORE_LENGTH (8 + 32)

#endif //_SHAPE_H_INCLUDED_
