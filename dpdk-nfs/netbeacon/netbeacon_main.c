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
#include "state.h"
#include "ticks.h"

#define IP_PROTOCOL_TCP 6

// The flow size model scores a packet from 0 to 100; above this its flow is expected to be long.
#define LONG_FLOW_SCORE 50
// A class above this is final: the flow needs no more statistics.
#define FINAL_CLASS 50

// Lengths are counted in bins of 16 bytes, and the flow models look at two of them.
#define LENGTH_BIN_BITS 4
#define FIRST_COUNTED_BIN 3
#define SECOND_COUNTED_BIN 5

// Lengths are scaled down before squaring so a flow's sum of squares fits 32 bits.
#define LENGTH_SCALE_BITS 2
#define SQUARE_SIGNIFICANT_BITS 4

#define NO_GAP_YET 0xffffffff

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

static uint32_t scaled_square(uint32_t length) { return approximate_square(length >> LENGTH_SCALE_BITS, SQUARE_SIGNIFICANT_BITS); }

static uint32_t in_bin(uint32_t length, uint32_t bin) { return (length >> LENGTH_BIN_BITS) == bin; }

static void start_statistics(uint32_t slot, uint32_t length) {
  uint16_t *packets;
  vector_borrow(state->packets, slot, (void **)&packets);
  *packets = 1;
  vector_return(state->packets, slot, packets);

  uint32_t *bytes;
  vector_borrow(state->bytes, slot, (void **)&bytes);
  *bytes = length;
  vector_return(state->bytes, slot, bytes);

  uint16_t *min_length;
  vector_borrow(state->min_lengths, slot, (void **)&min_length);
  *min_length = length;
  vector_return(state->min_lengths, slot, min_length);

  uint16_t *max_length;
  vector_borrow(state->max_lengths, slot, (void **)&max_length);
  *max_length = length;
  vector_return(state->max_lengths, slot, max_length);

  uint16_t *bin3_packets;
  vector_borrow(state->bin3_packets, slot, (void **)&bin3_packets);
  *bin3_packets = in_bin(length, FIRST_COUNTED_BIN);
  vector_return(state->bin3_packets, slot, bin3_packets);

  uint8_t *bin5_packets;
  vector_borrow(state->bin5_packets, slot, (void **)&bin5_packets);
  *bin5_packets = in_bin(length, SECOND_COUNTED_BIN);
  vector_return(state->bin5_packets, slot, bin5_packets);

  uint32_t *squares;
  vector_borrow(state->squares, slot, (void **)&squares);
  *squares = scaled_square(length);
  vector_return(state->squares, slot, squares);

  uint32_t *min_gap;
  vector_borrow(state->min_gaps, slot, (void **)&min_gap);
  *min_gap = NO_GAP_YET;
  vector_return(state->min_gaps, slot, min_gap);
}

struct statistics {
  uint32_t packets;
  uint32_t bytes;
  uint32_t min_length;
  uint32_t max_length;
  uint32_t bin3_packets;
  uint32_t bin5_packets;
  uint32_t squares;
  uint32_t min_gap;
};

static struct statistics update_statistics(uint32_t slot, uint32_t length, uint32_t gap) {
  struct statistics now;

  uint16_t *packets;
  vector_borrow(state->packets, slot, (void **)&packets);
  *packets += 1;
  now.packets = *packets;
  vector_return(state->packets, slot, packets);

  uint32_t *bytes;
  vector_borrow(state->bytes, slot, (void **)&bytes);
  *bytes += length;
  now.bytes = *bytes;
  vector_return(state->bytes, slot, bytes);

  uint16_t *min_length;
  vector_borrow(state->min_lengths, slot, (void **)&min_length);
  *min_length    = min(*min_length, length);
  now.min_length = *min_length;
  vector_return(state->min_lengths, slot, min_length);

  uint16_t *max_length;
  vector_borrow(state->max_lengths, slot, (void **)&max_length);
  *max_length    = max(*max_length, length);
  now.max_length = *max_length;
  vector_return(state->max_lengths, slot, max_length);

  uint16_t *bin3_packets;
  vector_borrow(state->bin3_packets, slot, (void **)&bin3_packets);
  *bin3_packets += in_bin(length, FIRST_COUNTED_BIN);
  now.bin3_packets = *bin3_packets;
  vector_return(state->bin3_packets, slot, bin3_packets);

  uint8_t *bin5_packets;
  vector_borrow(state->bin5_packets, slot, (void **)&bin5_packets);
  *bin5_packets += in_bin(length, SECOND_COUNTED_BIN);
  now.bin5_packets = *bin5_packets;
  vector_return(state->bin5_packets, slot, bin5_packets);

  uint32_t *squares;
  vector_borrow(state->squares, slot, (void **)&squares);
  *squares += scaled_square(length);
  now.squares = *squares;
  vector_return(state->squares, slot, squares);

  uint32_t *min_gap;
  vector_borrow(state->min_gaps, slot, (void **)&min_gap);
  *min_gap    = min(*min_gap, gap);
  now.min_gap = *min_gap;
  vector_return(state->min_gaps, slot, min_gap);

  return now;
}

// After 2^shift packets.
static int classify_flow(struct DecisionTree *model, uint32_t shift, const struct statistics *flow) {
  uint32_t mean_length = flow->bytes >> shift;

  // Variance = mean of squares - square of mean; the squares were summed scaled down.
  uint32_t scale           = 2 * LENGTH_SCALE_BITS;
  uint32_t mean_of_squares = shift <= scale ? flow->squares << (scale - shift) : flow->squares >> (shift - scale);
  uint32_t variance        = mean_of_squares - approximate_square(mean_length, SQUARE_SIGNIFICANT_BITS);

  uint32_t features[NUM_FLOW_FEATURES] = {
      flow->bin3_packets, flow->bin5_packets, mean_length, flow->max_length, flow->min_length, flow->min_gap, variance,
  };
  return decision_tree_predict(model, features);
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

  int final_class;
  if (cache_get(state->finished, &flow, &final_class)) {
    ipv4_header->time_to_live = final_class;
    NF_DEBUG("Finished flow, class %u", ipv4_header->time_to_live);
    return device;
  }

  // Both directions of a flow share its slot.
  uint32_t flow_hash = hash_obj_symmetric(&flow, sizeof(flow), FLOW_DIRECTIONS, 2);
  uint32_t slot      = flow_hash & (state->slots - 1);
  uint32_t time      = ticks(now);

  uint32_t *owner;
  uint8_t *slot_class;
  uint32_t *last_packet;
  vector_borrow(state->owners, slot, (void **)&owner);

  if (*owner == flow_hash) {
    vector_return(state->owners, slot, owner);

    vector_borrow(state->last_packets, slot, (void **)&last_packet);
    uint32_t gap = time - *last_packet;
    *last_packet = time;
    vector_return(state->last_packets, slot, last_packet);

    vector_borrow(state->classes, slot, (void **)&slot_class);

    uint32_t class_so_far = *slot_class;
    if (class_so_far <= FINAL_CLASS) {
      struct statistics flow_statistics = update_statistics(slot, length, gap);

      for (uint32_t i = 0; i < state->num_flow_models; i++) {
        if (flow_statistics.packets != state->flow_model_packets[i]) {
          continue;
        }

        *slot_class = classify_flow(state->flow_models[i], state->flow_model_shifts[i], &flow_statistics);
        NF_DEBUG("Slot %u at %u packets: class %u", slot, flow_statistics.packets, *slot_class);
        break;
      }
    } else {
      // Final: remembered once, by the first packet that finds it so.
      uint8_t *remembered;
      vector_borrow(state->remembered, slot, (void **)&remembered);
      uint32_t already_remembered = *remembered;
      *remembered                 = 1;
      vector_return(state->remembered, slot, remembered);

      if (!already_remembered) {
        struct Flow reverse;
        memset(&reverse, 0, sizeof(reverse));
        reverse.src_addr = flow.dst_addr;
        reverse.dst_addr = flow.src_addr;
        reverse.src_port = flow.dst_port;
        reverse.dst_port = flow.src_port;
        reverse.protocol = flow.protocol;
        cache_put(state->finished, &flow, *slot_class);
        cache_put(state->finished, &reverse, *slot_class);
      }
    }

    ipv4_header->time_to_live = *slot_class;
    vector_return(state->classes, slot, slot_class);

    return device;
  }

  // Not this flow's slot: the packet is classified alone, from its full transport header.
  uint32_t tcp_data_offset = 0;
  uint32_t tcp_window      = 0;
  uint32_t udp_length      = 0;

  if (ipv4_header->next_proto_id == IP_PROTOCOL_TCP) {
    struct tcp_hdr_after_ports *tcp = nf_then_get_tcp_hdr_after_ports(buffer);
    if (tcp == NULL) {
      NF_DEBUG("Truncated TCP, dropping");
      vector_return(state->owners, slot, owner);
      return DROP;
    }
    tcp_data_offset = tcp->data_offset >> 4;
    tcp_window      = rte_be_to_cpu_16(tcp->window);
  } else {
    struct udp_hdr_after_ports *udp = nf_then_get_udp_hdr_after_ports(buffer);
    if (udp == NULL) {
      NF_DEBUG("Truncated UDP, dropping");
      vector_return(state->owners, slot, owner);
      return DROP;
    }
    udp_length = rte_be_to_cpu_16(udp->length);
  }

  uint32_t packet_features[NUM_PACKET_FEATURES] = {
      ipv4_header->next_proto_id, length, ipv4_header->type_of_service, ipv4_header->time_to_live, tcp_data_offset, tcp_window, udp_length,
  };
  int flow_size_score = decision_tree_predict(state->flow_size_model, packet_features);
  int packet_class    = decision_tree_predict(state->packet_model, packet_features);

  vector_borrow(state->classes, slot, (void **)&slot_class);
  vector_borrow(state->last_packets, slot, (void **)&last_packet);

  // A flow expected to be long takes the slot if its holder is done with it or has gone quiet.
  uint32_t holder_class = *slot_class;
  if ((flow_size_score > LONG_FLOW_SCORE) & ((holder_class > FINAL_CLASS) | (time - *last_packet >= state->idle_timeout))) {
    NF_DEBUG("Slot %u taken, class %u", slot, packet_class);
    *owner       = flow_hash;
    *slot_class  = packet_class;
    *last_packet = time;
    start_statistics(slot, length);

    uint8_t *remembered;
    vector_borrow(state->remembered, slot, (void **)&remembered);
    *remembered = 0;
    vector_return(state->remembered, slot, remembered);
  }

  vector_return(state->owners, slot, owner);
  vector_return(state->classes, slot, slot_class);
  vector_return(state->last_packets, slot, last_packet);

  ipv4_header->time_to_live = packet_class;

  return device;
}
