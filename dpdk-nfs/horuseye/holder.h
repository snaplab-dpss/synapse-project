#ifndef _HOLDER_H_INCLUDED_
#define _HOLDER_H_INCLUDED_

#include <stdint.h>

#include "lib/util/boilerplate.h"

// The flow a first-bucket slot belongs to, by its hash, and when its last packet came (in ticks).
struct Holder {
  uint32_t flow_hash;
  uint32_t last_packet;
} PACKED_FOR_KLEE_VERIFICATION;

#ifdef KLEE_VERIFICATION
#include <klee/klee.h>
#include "lib/models/str-descr.h"

extern struct str_field_descr holder_descrs[2];
extern struct nested_field_descr holder_nests[0];
#endif // KLEE_VERIFICATION

#endif //_HOLDER_H_INCLUDED_
