#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <rte_byteorder.h>
#include <rte_common.h>
#include <rte_ethdev.h>
#include <rte_ip.h>
#include <rte_mbuf.h>
#include <rte_tcp.h>
#include <rte_udp.h>

#include "lib/util/packet-io.h"
#include "lib/util/tcpudp_hdr.h"
#include "lib/util/dns_hdr.h"

#ifdef KLEE_VERIFICATION
#include "lib/models/str-descr.h"
#include "lib/models/util/packet-io-control.h"
#include <rte_ether.h>
#endif // KLEE_VERIFICATION

// rte_ether
struct rte_ether_addr;
struct rte_ether_hdr;

#define IP_MIN_SIZE_WORDS 5
#define WORD_SIZE 4

#ifdef KLEE_VERIFICATION
static struct str_field_descr rte_ether_fields[] = {
    {offsetof(struct rte_ether_hdr, ether_type), sizeof(uint16_t), 0, "ether_type"},
    {offsetof(struct rte_ether_hdr, dst_addr), sizeof(struct rte_ether_addr), 0, "dst_addr"},
    {offsetof(struct rte_ether_hdr, src_addr), sizeof(struct rte_ether_addr), 0, "src_addr"}};
static struct str_field_descr rte_ipv4_fields[] = {{offsetof(struct rte_ipv4_hdr, version_ihl), sizeof(uint8_t), 0, "version_ihl"},
                                                   {offsetof(struct rte_ipv4_hdr, type_of_service), sizeof(uint8_t), 0, "type_of_service"},
                                                   {offsetof(struct rte_ipv4_hdr, total_length), sizeof(uint16_t), 0, "total_length"},
                                                   {offsetof(struct rte_ipv4_hdr, packet_id), sizeof(uint16_t), 0, "packet_id"},
                                                   {offsetof(struct rte_ipv4_hdr, fragment_offset), sizeof(uint16_t), 0, "fragment_offset"},
                                                   {offsetof(struct rte_ipv4_hdr, time_to_live), sizeof(uint8_t), 0, "time_to_live"},
                                                   {offsetof(struct rte_ipv4_hdr, next_proto_id), sizeof(uint8_t), 0, "next_proto_id"},
                                                   {offsetof(struct rte_ipv4_hdr, hdr_checksum), sizeof(uint16_t), 0, "hdr_checksum"},
                                                   {offsetof(struct rte_ipv4_hdr, src_addr), sizeof(uint32_t), 0, "src_addr"},
                                                   {offsetof(struct rte_ipv4_hdr, dst_addr), sizeof(uint32_t), 0, "dst_addr"}};
static struct str_field_descr tcpudp_fields[]   = {{offsetof(struct tcpudp_hdr, src_port), sizeof(uint16_t), 0, "src_port"},
                                                   {offsetof(struct tcpudp_hdr, dst_port), sizeof(uint16_t), 0, "dst_port"}};
static struct str_field_descr tcp_hdr_after_ports_fields[] = {
    {offsetof(struct tcp_hdr_after_ports, sequence), sizeof(uint32_t), 0, "sequence"},
    {offsetof(struct tcp_hdr_after_ports, acknowledgment), sizeof(uint32_t), 0, "acknowledgment"},
    {offsetof(struct tcp_hdr_after_ports, data_offset), sizeof(uint8_t), 0, "data_offset"},
    {offsetof(struct tcp_hdr_after_ports, flags), sizeof(uint8_t), 0, "flags"},
    {offsetof(struct tcp_hdr_after_ports, window), sizeof(uint16_t), 0, "window"},
    {offsetof(struct tcp_hdr_after_ports, checksum), sizeof(uint16_t), 0, "checksum"},
    {offsetof(struct tcp_hdr_after_ports, urgent_pointer), sizeof(uint16_t), 0, "urgent_pointer"},
};
static struct str_field_descr udp_hdr_after_ports_fields[] = {
    {offsetof(struct udp_hdr_after_ports, length), sizeof(uint16_t), 0, "length"},
    {offsetof(struct udp_hdr_after_ports, checksum), sizeof(uint16_t), 0, "checksum"},
};
static struct str_field_descr tcp_fields[]      = {
         {offsetof(struct rte_tcp_hdr, src_port), sizeof(uint16_t), 0, "src_port"},
         {offsetof(struct rte_tcp_hdr, dst_port), sizeof(uint16_t), 0, "dst_port"},
         {offsetof(struct rte_tcp_hdr, sent_seq), sizeof(uint32_t), 0, "seq_no"},
         {offsetof(struct rte_tcp_hdr, recv_ack), sizeof(uint32_t), 0, "ack_no"},
         {offsetof(struct rte_tcp_hdr, data_off), sizeof(uint8_t), 0, "data_off"},
         {offsetof(struct rte_tcp_hdr, tcp_flags), sizeof(uint8_t), 0, "flags"},
         {offsetof(struct rte_tcp_hdr, rx_win), sizeof(uint16_t), 0, "window"},
         {offsetof(struct rte_tcp_hdr, cksum), sizeof(uint16_t), 0, "checksum"},
         {offsetof(struct rte_tcp_hdr, tcp_urp), sizeof(uint16_t), 0, "urgent_ptr"},
};
static struct str_field_descr udp_fields[] = {
    {offsetof(struct rte_udp_hdr, src_port), sizeof(uint16_t), 0, "src_port"},
    {offsetof(struct rte_udp_hdr, dst_port), sizeof(uint16_t), 0, "dst_port"},
    {offsetof(struct rte_udp_hdr, dgram_len), sizeof(uint16_t), 0, "length"},
    {offsetof(struct rte_udp_hdr, dgram_cksum), sizeof(uint16_t), 0, "checksum"},
};
static struct nested_field_descr rte_ether_nested_fields[] = {
    {offsetof(struct rte_ether_hdr, dst_addr), 0, sizeof(uint8_t), 6, "src_addr_bytes"},
    {offsetof(struct rte_ether_hdr, src_addr), 0, sizeof(uint8_t), 6, "dst_addr_bytes"}};
static struct str_field_descr dns_hdr_fields[] = {
    {offsetof(struct dns_hdr, id), sizeof(uint16_t), 0, "id"},
    {offsetof(struct dns_hdr, flags_hi), sizeof(uint8_t), 0, "flags_hi"},
    {offsetof(struct dns_hdr, flags_lo), sizeof(uint8_t), 0, "flags_lo"},
    {offsetof(struct dns_hdr, q_count), sizeof(uint16_t), 0, "q_count"},
    {offsetof(struct dns_hdr, answer_count), sizeof(uint16_t), 0, "answer_count"},
    {offsetof(struct dns_hdr, auth_rec), sizeof(uint16_t), 0, "auth_rec"},
    {offsetof(struct dns_hdr, addn_rec), sizeof(uint16_t), 0, "addn_rec"},
};
#endif // KLEE_VERIFICATION

void nf_log_pkt(struct rte_ether_hdr *rte_ether_header, struct rte_ipv4_hdr *rte_ipv4_header, struct tcpudp_hdr *tcpudp_header);

bool nf_has_ipv4_header(struct rte_ether_hdr *header);
bool nf_has_tcpudp_header(struct rte_ipv4_hdr *header);
bool nf_has_dns_header(struct rte_udp_hdr *header);
bool nf_has_tcp_header(struct rte_ipv4_hdr *header);
bool nf_has_udp_header(struct rte_ipv4_hdr *header);

int nf_set_rte_ipv4_udptcp_checksum(struct rte_ipv4_hdr *ip_header, void *l4_header, void *packet);

uintmax_t nf_util_parse_int(const char *str, const char *name, int base, char next);

struct int_list_t {
  uintmax_t *list;
  size_t n;
};

struct int_list_t nf_util_parse_int_list(const char *str, const char *name, int base, char separator);

char *nf_mac_to_str(struct rte_ether_addr *addr);

char *nf_rte_ipv4_to_str(uint32_t addr);

#define MAX_N_CHUNKS 100
extern void *chunks_borrowed[];
extern size_t chunks_borrowed_num;

static inline void *nf_borrow_next_chunk(uint8_t **p, size_t length) {
  assert(chunks_borrowed_num < MAX_N_CHUNKS);
  void *chunk;
  packet_borrow_next_chunk(*p, length, &chunk);
  chunks_borrowed[chunks_borrowed_num] = chunk;
  chunks_borrowed_num++;
  return chunk;
}

#ifdef KLEE_VERIFICATION
#define CHUNK_LAYOUT_IMPL(pkt, len, fields, n_fields, nests, n_nests, tag)                                                                 \
  packet_set_next_chunk_layout(pkt, len, fields, n_fields, nests, n_nests, tag)
#else                                                                      // KLEE_VERIFICATION
#define CHUNK_LAYOUT_IMPL(pkt, len, fields, n_fields, nests, n_nests, tag) /*nothing*/
#endif                                                                     // KLEE_VERIFICATION

#define CHUNK_LAYOUT_N(pkt, str_name, fields, nests)                                                                                       \
  CHUNK_LAYOUT_IMPL(pkt, sizeof(struct str_name), fields, sizeof(fields) / sizeof(fields[0]), nests, sizeof(nests) / sizeof(nests[0]),     \
                    #str_name);

#define CHUNK_LAYOUT(pkt, str_name, fields)                                                                                                \
  CHUNK_LAYOUT_IMPL(pkt, sizeof(struct str_name), fields, sizeof(fields) / sizeof(fields[0]), NULL, 0, #str_name);

static inline void *nf_shrink_chunk(uint8_t **p, size_t length, struct rte_mbuf *mbuf) {
  assert(chunks_borrowed_num < MAX_N_CHUNKS);
  assert(chunks_borrowed_num);
  packet_shrink_chunk((void **)p, length, chunks_borrowed, chunks_borrowed_num, mbuf);
  return chunks_borrowed[chunks_borrowed_num - 1];
}

static inline void *nf_insert_new_chunk(uint8_t **p, size_t length, struct rte_mbuf *mbuf) {
  assert(chunks_borrowed_num < MAX_N_CHUNKS);
  assert(chunks_borrowed_num);

  // Do not really trace the ip options chunk, as it's length
  // is unknown statically
  CHUNK_LAYOUT_IMPL(*p, 1, NULL, 0, NULL, 0, "new_hdr");
  packet_insert_new_chunk((void **)p, length, chunks_borrowed, &chunks_borrowed_num, mbuf);

  return chunks_borrowed[chunks_borrowed_num - 1];
}

static inline void *nf_get_borrowed_chunk(uint32_t chunk_i) {
  assert(chunk_i < chunks_borrowed_num);
  return chunks_borrowed[chunk_i];
}

static inline void nf_return_all_chunks(void *p) {
  while (chunks_borrowed_num != 0) {
    packet_return_chunk(p, chunks_borrowed[chunks_borrowed_num - 1]);
    chunks_borrowed_num--;
  }
}

static inline void nf_return_chunk(uint8_t **p) {
  if (chunks_borrowed_num != 0) {
    packet_return_chunk(*p, chunks_borrowed[chunks_borrowed_num - 1]);
    chunks_borrowed_num--;
  }
}

static inline struct rte_ether_hdr *nf_then_get_ether_header(uint8_t **p) {
  CHUNK_LAYOUT_N(*p, rte_ether_hdr, rte_ether_fields, rte_ether_nested_fields);
  void *hdr = nf_borrow_next_chunk(p, sizeof(struct rte_ether_hdr));
  return (struct rte_ether_hdr *)hdr;
}

static inline struct rte_ipv4_hdr *nf_then_get_ipv4_header(void *rte_ether_header_, uint8_t **p) {
  struct rte_ether_hdr *rte_ether_header = (struct rte_ether_hdr *)rte_ether_header_;

  uint16_t unread_len = packet_get_unread_length(p);
  if ((!nf_has_ipv4_header(rte_ether_header)) | (unread_len < sizeof(struct rte_ipv4_hdr))) {
    return NULL;
  }

  CHUNK_LAYOUT(p, rte_ipv4_hdr, rte_ipv4_fields);
  struct rte_ipv4_hdr *hdr = (struct rte_ipv4_hdr *)nf_borrow_next_chunk(p, sizeof(struct rte_ipv4_hdr));

  return hdr;
}

static inline struct rte_ipv4_hdr *nf_then_get_ipv4_header_with_options(void *rte_ether_header_, uint8_t **p, uint8_t **ip_options) {
  struct rte_ether_hdr *rte_ether_header = (struct rte_ether_hdr *)rte_ether_header_;
  *ip_options                            = NULL;

  uint16_t unread_len = packet_get_unread_length(p);
  if ((!nf_has_ipv4_header(rte_ether_header)) | (unread_len < sizeof(struct rte_ipv4_hdr))) {
    return NULL;
  }

  CHUNK_LAYOUT(p, rte_ipv4_hdr, rte_ipv4_fields);
  struct rte_ipv4_hdr *hdr = (struct rte_ipv4_hdr *)nf_borrow_next_chunk(p, sizeof(struct rte_ipv4_hdr));

  uint8_t ihl = hdr->version_ihl & 0x0f;
  if ((ihl < IP_MIN_SIZE_WORDS) | (unread_len < rte_be_to_cpu_16(hdr->total_length))) {
    return NULL;
  }
  uint16_t ip_options_length = (ihl - IP_MIN_SIZE_WORDS) * WORD_SIZE;
  if ((ip_options_length != 0) & (unread_len - sizeof(struct rte_ipv4_hdr) >= ip_options_length)) {
    // Do not really trace the ip options chunk, as it's length
    // is unknown statically
    CHUNK_LAYOUT_IMPL(*p, 1, NULL, 0, NULL, 0, "ipv4_options");
    *ip_options = (uint8_t *)nf_borrow_next_chunk(p, ip_options_length);
  }
  return hdr;
}

static inline struct tcpudp_hdr *nf_then_get_tcpudp_header(struct rte_ipv4_hdr *ip_header, uint8_t **p) {
  if ((!nf_has_tcpudp_header(ip_header)) | (packet_get_unread_length(p) < sizeof(struct tcpudp_hdr))) {
    return NULL;
  }
  CHUNK_LAYOUT(*p, tcpudp_hdr, tcpudp_fields);
  return (struct tcpudp_hdr *)nf_borrow_next_chunk(p, sizeof(struct tcpudp_hdr));
}

// After nf_then_get_tcpudp_header; NULL if the packet is too short.
static inline struct tcp_hdr_after_ports *nf_then_get_tcp_hdr_after_ports(uint8_t **p) {
  if (packet_get_unread_length(p) < sizeof(struct tcp_hdr_after_ports)) {
    return NULL;
  }
  CHUNK_LAYOUT(*p, tcp_hdr_after_ports, tcp_hdr_after_ports_fields);
  return (struct tcp_hdr_after_ports *)nf_borrow_next_chunk(p, sizeof(struct tcp_hdr_after_ports));
}

static inline struct udp_hdr_after_ports *nf_then_get_udp_hdr_after_ports(uint8_t **p) {
  if (packet_get_unread_length(p) < sizeof(struct udp_hdr_after_ports)) {
    return NULL;
  }
  CHUNK_LAYOUT(*p, udp_hdr_after_ports, udp_hdr_after_ports_fields);
  return (struct udp_hdr_after_ports *)nf_borrow_next_chunk(p, sizeof(struct udp_hdr_after_ports));
}

static inline struct rte_tcp_hdr *nf_then_get_tcp_header(struct rte_ipv4_hdr *ip_header, uint8_t **p) {
  if ((!nf_has_tcp_header(ip_header)) | (packet_get_unread_length(p) < sizeof(struct rte_tcp_hdr))) {
    return NULL;
  }
  CHUNK_LAYOUT(*p, rte_tcp_hdr, tcp_fields);
  return (struct rte_tcp_hdr *)nf_borrow_next_chunk(p, sizeof(struct rte_tcp_hdr));
}

static inline struct rte_udp_hdr *nf_then_get_udp_header(struct rte_ipv4_hdr *ip_header, uint8_t **p) {
  if ((!nf_has_udp_header(ip_header)) | (packet_get_unread_length(p) < sizeof(struct rte_udp_hdr))) {
    return NULL;
  }
  CHUNK_LAYOUT(*p, rte_udp_hdr, udp_fields);
  return (struct rte_udp_hdr *)nf_borrow_next_chunk(p, sizeof(struct rte_udp_hdr));
}

// Borrows the DNS message the UDP header says is there, in one piece. Its variable-length insides
// are then read with dns_get_name() / dns_get_address(), which are modeled: walking them here
// would make the number of reads depend on the bytes just read, forking symbolic execution at
// every step that could end the name or the record chain, and copying everything the NF does
// afterwards into each arm.
//
// The chunk is laid out as the fixed header, so those fields are readable directly, while the
// borrow consumes the whole message so the cursor lands on whatever follows it.
static inline struct dns_hdr *nf_then_get_dns_message(struct rte_udp_hdr *udp_header, uint8_t **p, uint16_t *length) {
  uint16_t datagram = rte_be_to_cpu_16(udp_header->dgram_len);

  if (datagram < sizeof(struct rte_udp_hdr) + sizeof(struct dns_hdr)) {
    return NULL;
  }

  uint16_t message = datagram - sizeof(struct rte_udp_hdr);

  // Only the front of a long message is read, rather than giving up on it. A DNS message carries
  // its header, then the question, then the answers, and everything read here is in that order --
  // what a bound cuts off is the authority and additional records, which nothing looks at.
  if (message > DNS_MAX_MESSAGE) {
    message = DNS_MAX_MESSAGE;
  }

  if (packet_get_unread_length(p) < message) {
    return NULL;
  }

  CHUNK_LAYOUT(*p, dns_hdr, dns_hdr_fields);
  struct dns_hdr *header = (struct dns_hdr *)nf_borrow_next_chunk(p, message);

  *length = message;
  return header;
}
