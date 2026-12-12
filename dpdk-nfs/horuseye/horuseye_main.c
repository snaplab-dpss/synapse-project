// Detection of abnormal traffic bursts, after HorusEye's data plane (Dong et al., "HorusEye: A
// Realtime IoT Malicious Traffic Detection Framework using Programmable Switches", USENIX Security
// 2023). A burst is a run of a flow's packets, in both directions, that ends after BURST_PACKETS
// packets or a silence of the burst timeout. Bursts are kept in two hash-indexed buckets, and one
// that is over is judged by its packet count and total length against a whitelist. Every packet
// goes back out; the one that finds an abnormal burst over carries a mark.

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include <rte_byteorder.h>

#include "nf.h"
#include "nf-log.h"
#include "nf-util.h"

#include "lib/util/math.h"

#include "config.h"
#include "flow.h"
#include "holder.h"
#include "shape.h"
#include "state.h"
#include "ticks.h"

#define BURST_PACKETS 14

// The source address a packet leaves with when the burst it found over was abnormal.
static const struct rte_ether_addr ABNORMAL_MARK = {{0xab, 0xab, 0xab, 0xab, 0xab, 0xab}};

// A flow's two directions differ by the order of its addresses and of its ports.
static const struct symmetric_pair FLOW_DIRECTIONS[] = {
    {offsetof(struct Flow, src_addr), offsetof(struct Flow, dst_addr), sizeof(uint32_t)},
    {offsetof(struct Flow, src_port), offsetof(struct Flow, dst_port), sizeof(uint16_t)},
};

struct nf_config config;
struct State *state;

bool nf_init(void) {
  state = alloc_state();
  return state != NULL;
}

// Counts a packet into the burst in `slot`, or starts the next burst with it if that one is over:
// it has BURST_PACKETS packets, or `gap` ticks of silence reach the burst timeout. Returns whether
// a burst was found over that the whitelist does not call normal.
static bool count_packet(struct Vector *packets_of, struct Vector *bytes_of, struct LPM *whitelist, uint32_t slot, uint32_t gap, uint32_t length,
                         uint8_t protocol) {
  uint32_t *packets;
  vector_borrow(packets_of, slot, (void **)&packets);
  uint32_t burst_packets = *packets;
  uint32_t over          = (gap >= state->burst_timeout) | (burst_packets == BURST_PACKETS);
  if (over) {
    *packets = 1;
  } else {
    *packets = burst_packets + 1;
  }
  vector_return(packets_of, slot, packets);

  uint32_t *bytes;
  vector_borrow(bytes_of, slot, (void **)&bytes);
  uint32_t burst_bytes = *bytes;
  if (over) {
    *bytes = length;
  } else {
    *bytes = burst_bytes + length;
  }
  vector_return(bytes_of, slot, bytes);

  // A slot's first packet finds no burst there.
  if (!over || burst_packets == 0) {
    return false;
  }

  struct BurstShape shape;
  shape.protocol = protocol;
  shape.packets  = rte_cpu_to_be_32(burst_packets);
  shape.bytes    = rte_cpu_to_be_32(burst_bytes);

  int normal;
  return !lpm_lookup(whitelist, &shape, &normal);
}

int nf_process(uint16_t device, uint8_t **buffer, uint16_t packet_length, time_ns_t now, struct rte_mbuf *mbuf) {
  (void)packet_length;
  (void)mbuf;

  struct rte_ether_hdr *ether_header = nf_then_get_ether_header(buffer);

  struct rte_ipv4_hdr *ipv4_header = nf_then_get_ipv4_header(ether_header, buffer);
  if (ipv4_header == NULL) {
    NF_DEBUG("Not IPv4, dropping");
    return DROP;
  }

  struct tcpudp_hdr *ports = nf_then_get_tcpudp_header(ipv4_header, buffer);
  if (ports == NULL) {
    NF_DEBUG("Not TCP/UDP, dropping");
    return DROP;
  }

  uint32_t length = rte_be_to_cpu_16(ipv4_header->total_length);

  struct Flow flow;
  memset(&flow, 0, sizeof(flow));
  flow.src_addr = ipv4_header->src_addr;
  flow.dst_addr = ipv4_header->dst_addr;
  flow.src_port = ports->src_port;
  flow.dst_port = ports->dst_port;
  flow.protocol = ipv4_header->next_proto_id;

  // Both directions of a flow share its slots.
  uint32_t flow_hash = hash_obj_symmetric(&flow, sizeof(flow), FLOW_DIRECTIONS, 2);
  uint32_t slot_1    = flow_hash & (state->slots - 1);
  uint32_t slot_2    = (flow_hash >> 16) & (state->slots - 1);
  uint32_t time      = ticks(now);

  uint8_t protocol = ipv4_header->next_proto_id;
  bool abnormal;

  // The first slot is the flow's if it holds it already, or if its holder has gone quiet (or the
  // slot never had one): then the holder's burst is over.
  struct Holder *holder;
  vector_borrow(state->holders, slot_1, (void **)&holder);
  uint32_t gap = time - holder->last_packet;

  if ((holder->flow_hash == flow_hash) | (gap >= state->burst_timeout)) {
    holder->flow_hash   = flow_hash;
    holder->last_packet = time;
    vector_return(state->holders, slot_1, holder);

    abnormal = count_packet(state->packets_1, state->bytes_1, state->whitelist_1, slot_1, gap, length, protocol);
  } else {
    vector_return(state->holders, slot_1, holder);

    // The second bucket keeps no holder: flows that also collide there share a burst.
    uint32_t *last_packet;
    vector_borrow(state->last_packets_2, slot_2, (void **)&last_packet);
    uint32_t gap_2 = time - *last_packet;
    *last_packet   = time;
    vector_return(state->last_packets_2, slot_2, last_packet);

    abnormal = count_packet(state->packets_2, state->bytes_2, state->whitelist_2, slot_2, gap_2, length, protocol);
  }

  if (abnormal) {
    NF_DEBUG("Abnormal burst");
    ether_header->src_addr = ABNORMAL_MARK;
  }

  return device;
}
