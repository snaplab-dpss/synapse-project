#ifndef _FLOW_H_INCLUDED_
#define _FLOW_H_INCLUDED_

#include <stdint.h>

#include "lib/util/boilerplate.h"

// In network order, as one direction's packets carry it.
struct Flow {
  uint32_t src_addr;
  uint32_t dst_addr;
  uint16_t src_port;
  uint16_t dst_port;
  uint8_t protocol;
} PACKED_FOR_KLEE_VERIFICATION;

#ifdef KLEE_VERIFICATION
#include <klee/klee.h>
#include "lib/models/str-descr.h"

extern struct str_field_descr flow_descrs[5];
extern struct nested_field_descr flow_nests[0];
#endif // KLEE_VERIFICATION

#endif //_FLOW_H_INCLUDED_
