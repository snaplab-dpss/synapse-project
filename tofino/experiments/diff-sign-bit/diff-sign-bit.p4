#include <core.p4>
#include <t2na.p4>

// Is a < b, on 32 bits, from the sign of a - b? Synapse's helper writes the sign straight into a
// 1-bit field, `diff_sign_bit = (a - b)[31:31]`, for a gateway to test.
//
// VARIANT 1: the helper as synapse emits it, b a constant.
// VARIANT 2: the helper as synapse emits it, b a field.
// VARIANT 3: the difference into a 32-bit field; the gateway tests its top bit.
// VARIANT 4: as 3, with the constant first (b - a): the sign says whether b < a.
#ifndef VARIANT
#define VARIANT 1
#endif

const bit<32> BOUND = 15258;

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<32> a; bit<32> b; bit<8> sign; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<32> a; bit<32> b; bit<32> diff; }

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
  bit<1> diff_sign_bit;
  action calculate_diff_32b(bit<32> a, bit<32> b) { diff_sign_bit = (a - b)[31:31]; }
  // As in synapse's output, the compared value is computed into metadata by an action of its own.
  action load() { md.a = hdr.v.a; md.b = hdr.v.b; }
  action subtract() { md.diff = md.a - BOUND; }
  action subtract_from() { md.diff = BOUND - md.a; }

  apply {
    load();
#if VARIANT == 1
    calculate_diff_32b(md.a, BOUND);
    if (diff_sign_bit == 1) { hdr.v.sign = 1; } else { hdr.v.sign = 0; }
#elif VARIANT == 2
    calculate_diff_32b(md.a, md.b);
    if (diff_sign_bit == 1) { hdr.v.sign = 1; } else { hdr.v.sign = 0; }
#elif VARIANT == 3
    subtract();
    if (md.diff[31:31] == 1) { hdr.v.sign = 1; } else { hdr.v.sign = 0; }
#else
    subtract_from();
    if (md.diff[31:31] == 1) { hdr.v.sign = 1; } else { hdr.v.sign = 0; }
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
