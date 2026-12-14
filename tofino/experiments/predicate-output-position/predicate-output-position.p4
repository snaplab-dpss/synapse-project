#include <core.p4>
#include <t2na.p4>

// One paired register entry {owner, time}. A packet tests the owner against its flow and the time
// against its own, writes both on either test, and returns the predicate over the two tests and
// the entry as it was. Which outputs, in which order and of which type, does the model run?
//
// VARIANT 0: the predicate only (RegisterAction), bit<4>.
// VARIANT 1: predicate first, then the two halves (RegisterAction3), bit<4>.
// VARIANT 2: the two halves first, then the predicate, bit<4>.
// VARIANT 3: the two halves first, then the predicate, bit<16>.
// VARIANT 4: predicate first, then the two halves, bit<16>.
#ifndef VARIANT
#define VARIANT 1
#endif

#if VARIANT == 3 || VARIANT == 4
#define PRED_T bit<16>
#else
#define PRED_T bit<4>
#endif

const bit<32> TIMEOUT = 100;

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<16> index; bit<32> flow; bit<32> now; bit<16> outcome; bit<32> old_owner; bit<32> old_time; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { PRED_T outcome; bit<32> old_owner; bit<32> old_time; }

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
  Register<slot_t, bit<16>>(1024) slots;

#define TESTS                                              \
  bool match = value.owner == hdr.v.flow;                  \
  bool expired = hdr.v.now - value.time >= TIMEOUT;
#define WRITE                                              \
  if (match || expired) {                                  \
    value.owner = hdr.v.flow;                              \
    value.time = hdr.v.now;                                \
  }

#if VARIANT == 0
  RegisterAction<slot_t, bit<16>, PRED_T>(slots) take = {
    void apply(inout slot_t value, out PRED_T outcome) {
      TESTS
      outcome = this.predicate(match, expired);
      WRITE
    }
  };
  action touch() { md.outcome = take.execute(hdr.v.index); }
#elif VARIANT == 1 || VARIANT == 4
  RegisterAction3<slot_t, bit<16>, PRED_T, bit<32>, bit<32>>(slots) take = {
    void apply(inout slot_t value, out PRED_T outcome, out bit<32> old_owner, out bit<32> old_time) {
      TESTS
      outcome = this.predicate<PRED_T>(match, expired);
      old_owner = value.owner;
      old_time = value.time;
      WRITE
    }
  };
  action touch() { md.outcome = take.execute(hdr.v.index, md.old_owner, md.old_time); }
#else
  RegisterAction3<slot_t, bit<16>, bit<32>, bit<32>, PRED_T>(slots) take = {
    void apply(inout slot_t value, out bit<32> old_owner, out bit<32> old_time, out PRED_T outcome) {
      TESTS
      old_owner = value.owner;
      old_time = value.time;
      outcome = this.predicate<PRED_T>(match, expired);
      WRITE
    }
  };
  action touch() { md.old_owner = take.execute(hdr.v.index, md.old_time, md.outcome); }
#endif

  apply {
    touch();
    // Decoded as synapse does, never copied: copied whole into a header, a bit<16> predicate gets
    // no PHV container.
    if (md.outcome == 1) {
      hdr.v.outcome = 1;
    } else if (md.outcome == 2) {
      hdr.v.outcome = 2;
    } else if (md.outcome == 4) {
      hdr.v.outcome = 4;
    } else if (md.outcome == 8) {
      hdr.v.outcome = 8;
    } else {
      hdr.v.outcome = 0;
    }
#if VARIANT != 0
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
