#include <core.p4>
#include <t2na.p4>

// A slot holds the flow that owns it and when that flow was last seen. A packet takes the slot if
// it is the owner's or the owner has gone quiet, and needs to know which of the two held.
// VARIANT 0: as 1, but the register takes the time straight from the timestamp slice (does not fit).
// VARIANT 1: one paired register entry; one action tests both, writes both, returns this.predicate().
// VARIANT 2: as 1, and a second register counts packets per slot with the outcome as its outside bit.
// VARIANT 3: as 1, but the two flags come back as two return values (RegisterAction2).
// VARIANT 4: as 2, and the entry as it was comes back too (RegisterAction3: predicate, owner, time).
// VARIANT 5: as 2 with 65536 slots, as two registers of 32768 picked by the index's top bit.
#ifndef VARIANT
#define VARIANT 5
#endif

#ifndef SLOTS
#define SLOTS 32768
#endif

// About 2 s in ticks of 1024 ns: long next to the model's pace, for test.py.
const bit<32> TIMEOUT = 2000000;
const bit<32> BURST_PACKETS = 15;

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<16> index; bit<32> flow; bit<8> match; bit<8> expired; bit<32> count; bit<32> old_owner; bit<32> old_time; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<32> ticks; bit<32> now; bit<32> old_owner; bit<32> old_time; bit<4> outcome; bit<8> match; bit<8> expired; bit<1> fresh; }

struct slot_t { bit<32> owner; bit<32> time; }

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start {
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.v);
    transition accept;
  }
}

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md, in ingress_intrinsic_metadata_from_parser_t ig_prsr_md,
                inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md, inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
#if VARIANT == 5
  Register<slot_t, bit<15>>(32768) slots_low;
  Register<slot_t, bit<15>>(32768) slots_high;
#else
  Register<slot_t, bit<16>>(SLOTS) slots;
#endif
  Register<bit<32>, bit<16>>(65536) packets;

#if VARIANT == 0
  action set_now() { md.now = ig_prsr_md.global_tstamp[41:10]; }
#else
  // The slice is not byte-aligned, and next to a second 32-bit input the register's input
  // crossbar does not take it as it is: an identity hash hands it over realigned.
  action set_ticks() { md.ticks = ig_prsr_md.global_tstamp[41:10]; }
  Hash<bit<32>>(HashAlgorithm_t.IDENTITY) realign;
  action set_now() { md.now = realign.get({md.ticks}); }
#endif

#if VARIANT == 3
  RegisterAction2<slot_t, bit<16>, bit<8>, bit<8>>(slots) take = {
    void apply(inout slot_t value, out bit<8> match, out bit<8> expired) {
      match = 0;
      expired = 0;
      if (value.owner == hdr.v.flow) { match = 1; }
      if (md.now - value.time >= TIMEOUT) { expired = 1; }
      if (value.owner == hdr.v.flow || md.now - value.time >= TIMEOUT) {
        value.owner = hdr.v.flow;
        value.time = md.now;
      }
    }
  };
  action touch() { md.match = take.execute(hdr.v.index, md.expired); }
#elif VARIANT == 5
#define TAKE(name, reg)                                        \
  RegisterAction<slot_t, bit<15>, bit<4>>(reg) name = {        \
    void apply(inout slot_t value, out bit<4> outcome) {       \
      bool match = value.owner == hdr.v.flow;                  \
      bool expired = md.now - value.time >= TIMEOUT;           \
      outcome = this.predicate(match, expired);                \
      if (match || expired) {                                  \
        value.owner = hdr.v.flow;                              \
        value.time = md.now;                                   \
      }                                                        \
    }                                                          \
  }
  TAKE(take_low, slots_low);
  TAKE(take_high, slots_high);
  action touch_low() { md.outcome = take_low.execute(hdr.v.index[14:0]); }
  action touch_high() { md.outcome = take_high.execute(hdr.v.index[14:0]); }
#elif VARIANT == 4
  RegisterAction3<slot_t, bit<16>, bit<4>, bit<32>, bit<32>>(slots) take = {
    void apply(inout slot_t value, out bit<4> outcome, out bit<32> old_owner, out bit<32> old_time) {
      bool match = value.owner == hdr.v.flow;
      bool expired = md.now - value.time >= TIMEOUT;
      outcome = this.predicate<bit<4>>(match, expired);
      old_owner = value.owner;
      old_time = value.time;
      if (match || expired) {
        value.owner = hdr.v.flow;
        value.time = md.now;
      }
    }
  };
  action touch() { md.outcome = take.execute(hdr.v.index, md.old_owner, md.old_time); }
#else
  RegisterAction<slot_t, bit<16>, bit<4>>(slots) take = {
    void apply(inout slot_t value, out bit<4> outcome) {
      bool match = value.owner == hdr.v.flow;
      bool expired = md.now - value.time >= TIMEOUT;
      outcome = this.predicate(match, expired);
      if (match || expired) {
        value.owner = hdr.v.flow;
        value.time = md.now;
      }
    }
  };
  action touch() { md.outcome = take.execute(hdr.v.index); }
#endif

  // this.predicate() is one-hot over (expired, match): bit 0 neither, 1 match only, 2 expired only, 3 both.
  action neither() { hdr.v.match = 0; hdr.v.expired = 0; md.fresh = 0; }
  action match_only() { hdr.v.match = 1; hdr.v.expired = 0; md.fresh = 0; }
  action expired_only() { hdr.v.match = 0; hdr.v.expired = 1; md.fresh = 1; }
  action both() { hdr.v.match = 1; hdr.v.expired = 1; md.fresh = 1; }
  table decode {
    key = { md.outcome: exact; }
    actions = { neither; match_only; expired_only; both; }
    const entries = { 1: neither(); 2: match_only(); 4: expired_only(); 8: both(); }
    const default_action = neither();
    size = 4;
  }

  RegisterAction<bit<32>, bit<16>, bit<32>>(packets) count = {
    void apply(inout bit<32> value, out bit<32> rv) {
      if (md.fresh == 1 || value == BURST_PACKETS) { value = 1; } else { value = value + 1; }
      rv = value;
    }
  };
  action count_packet() { hdr.v.count = count.execute(hdr.v.index); }

  apply {
#if VARIANT != 0
    set_ticks();
#endif
    set_now();
#if VARIANT == 5
    if (hdr.v.index[15:15] == 0) { touch_low(); } else { touch_high(); }
#else
    touch();
#endif
#if VARIANT == 3
    hdr.v.match = md.match;
    hdr.v.expired = md.expired;
#else
    decode.apply();
#endif
#if VARIANT == 2 || VARIANT == 4 || VARIANT == 5
    count_packet();
#endif
#if VARIANT == 4
    hdr.v.old_owner = md.old_owner;
    hdr.v.old_time = md.old_time;
#endif
    ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;
    ig_tm_md.bypass_egress = 1;
  }
}

control IngressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t md, in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md) {
  apply { pkt.emit(hdr); }
}
parser EgressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out egress_intrinsic_metadata_t eg_intr_md) {
  state start { pkt.extract(eg_intr_md); transition accept; }
}
control Egress(inout headers_t hdr, inout metadata_t md, in egress_intrinsic_metadata_t eg_intr_md, in egress_intrinsic_metadata_from_parser_t eg_prsr_md,
               inout egress_intrinsic_metadata_for_deparser_t eg_dprsr_md, inout egress_intrinsic_metadata_for_output_port_t eg_oport_md) {
  apply {}
}
control EgressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t md, in egress_intrinsic_metadata_for_deparser_t eg_dprsr_md) {
  apply { pkt.emit(hdr); }
}
Pipeline(IngressParser(), Ingress(), IngressDeparser(), EgressParser(), Egress(), EgressDeparser()) pipe;
Switch(pipe) main;
