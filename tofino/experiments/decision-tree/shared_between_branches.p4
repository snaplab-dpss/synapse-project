#include <core.p4>
#include <t2na.p4>

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header features_h {
  bit<16> f0;
  bit<8> f1;
  bit<16> f2;
  bit<16> f3;
  bit<16> f4;
  bit<32> f5;
  bit<32> f6;
  bit<8> prediction;
}
struct headers_t { ethernet_h ethernet; features_h f; }
struct metadata_t {
  bit<16> a;
  bit<16> b;
  bit<8> c5;
  bit<8> c6;

}

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start {
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.f);
    transition accept;
  }
}

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
  action predict(bit<8> value) { hdr.f.prediction = value; }
  table tree {
    key = {
      md.a: range;
      md.b: range;
    }
    actions = { predict; }
    size = 512;
  }
  action from_first() { md.a = hdr.f.f0; md.b = hdr.f.f2; }
  action from_second() { md.a = hdr.f.f3; md.b = hdr.f.f4; }
  apply {
    if (hdr.f.f1 == 6) {
      from_first();
      tree.apply();
    } else {
      from_second();
      tree.apply();
      hdr.f.f1 = hdr.f.prediction;
    }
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
