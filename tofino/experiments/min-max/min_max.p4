#include <core.p4>
#include <t2na.p4>

#define bswap32(x) (x[7:0] ++ x[15:8] ++ x[23:16] ++ x[31:24])
#define bswap16(x) (x[7:0] ++ x[15:8])

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h {
  bit<32> a; bit<32> b; bit<16> c; bit<16> d;
  bit<32> low32; bit<32> high32; bit<16> low16; bit<16> high16;
  bit<32> low32_swapped; bit<32> high32_swapped;
}
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<32> a; bit<32> b; }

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
  // Both results of a pair in one action, on fields as they are on the wire.
  action wire_order() {
    hdr.v.low32  = min(hdr.v.a, hdr.v.b);
    hdr.v.high32 = max(hdr.v.a, hdr.v.b);
    hdr.v.low16  = min(hdr.v.c, hdr.v.d);
    hdr.v.high16 = max(hdr.v.c, hdr.v.d);
  }
  // On the byte-reversed values (the number a little-endian host reads from the same bytes).
  action reverse() {
    md.a = bswap32(hdr.v.a);
    md.b = bswap32(hdr.v.b);
  }
  action host_order() {
    hdr.v.low32_swapped  = min(md.a, md.b);
    hdr.v.high32_swapped = max(md.a, md.b);
  }
  apply {
    wire_order();
    reverse();
    host_order();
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
