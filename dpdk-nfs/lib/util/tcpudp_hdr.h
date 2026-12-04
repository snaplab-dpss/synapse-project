#ifndef _TCPUDP_H_INCLUDED_
#define _TCPUDP_H_INCLUDED_

#include <stdint.h>

struct tcpudp_hdr {
  uint16_t src_port;
  uint16_t dst_port;
}
#ifdef _NO_VERIFAST_
__attribute__((__packed__)) // VeriFast does not understand attributes
#endif                      //_NO_VERIFAST_
;

struct tcp_hdr_after_ports {
  uint32_t sequence;
  uint32_t acknowledgment;
  uint8_t data_offset;
  uint8_t flags;
  uint16_t window;
  uint16_t checksum;
  uint16_t urgent_pointer;
}
#ifdef _NO_VERIFAST_
__attribute__((__packed__))
#endif //_NO_VERIFAST_
;

struct udp_hdr_after_ports {
  uint16_t length;
  uint16_t checksum;
}
#ifdef _NO_VERIFAST_
__attribute__((__packed__))
#endif //_NO_VERIFAST_
;

#endif //_TCPUDP_H_INCLUDED_
