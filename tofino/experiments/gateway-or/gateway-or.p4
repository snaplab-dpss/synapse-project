#include <core.p4>
#include <t2na.p4>

// NetBeacon's `pred <= 50 || (score <= 50 && recent == 1)`, all three 8-bit fields that tables of
// the stage before set, guarding a table.
// VARIANT 0: a bool set by one gateway per alternative, then a gateway on the bool (what synapse
//            emitted).
// VARIANT 1: one if with the whole condition.
#ifndef VARIANT
#define VARIANT 1
#endif

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<8> a; bit<8> b; bit<8> c; bit<8> result; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<8> pred; bit<8> score; bit<8> recent; }

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start {
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.v);
    transition accept;
  }
}

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
  action load() { md.pred = hdr.v.a; md.score = hdr.v.b; md.recent = hdr.v.c; }
  action mark(bit<8> x) { hdr.v.result = x; }
  table guarded { key = { hdr.v.a: exact; } actions = { mark; } size = 64; }
  apply {
    load();
#if VARIANT == 0
    bool cond = false;
    if (md.pred <= 50) { cond = true; }
    if (md.score <= 50) {
      if (md.recent == 1) { cond = true; }
    }
    if (cond) { guarded.apply(); }
#else
    if (md.pred <= 50 || (md.score <= 50 && md.recent == 1)) { guarded.apply(); }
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
