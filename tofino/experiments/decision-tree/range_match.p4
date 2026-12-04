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
  action code5(bit<8> code) { md.c5 = code; }
  table feature5 {
    key = { hdr.f.f5: ternary; }
    actions = { code5; }
    size = 1024;
  }
  action code6(bit<8> code) { md.c6 = code; }
  table feature6 {
    key = { hdr.f.f6: ternary; }
    actions = { code6; }
    size = 1024;
  }
  table tree {
    key = {
      hdr.f.f0: range;
      hdr.f.f1: range;
      hdr.f.f2: range;
      hdr.f.f3: range;
      hdr.f.f4: range;
      md.c5: range;
      md.c6: range;
    }
    actions = { predict; }
    size = 512;
  }

  apply {
    feature5.apply();
    feature6.apply();
    tree.apply();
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
