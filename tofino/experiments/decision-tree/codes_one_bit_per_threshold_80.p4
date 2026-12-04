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
  bit<80> c0;
  bit<80> c1;
  bit<80> c2;
  bit<80> c3;
  bit<80> c4;
  bit<80> c5;
  bit<80> c6;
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
  action code0(bit<80> code) { md.c0 = code; }
  table feature0 {
    key = { hdr.f.f0: ternary; }
    actions = { code0; }
    size = 1024;
  }
  action code1(bit<80> code) { md.c1 = code; }
  table feature1 {
    key = { hdr.f.f1: ternary; }
    actions = { code1; }
    size = 1024;
  }
  action code2(bit<80> code) { md.c2 = code; }
  table feature2 {
    key = { hdr.f.f2: ternary; }
    actions = { code2; }
    size = 1024;
  }
  action code3(bit<80> code) { md.c3 = code; }
  table feature3 {
    key = { hdr.f.f3: ternary; }
    actions = { code3; }
    size = 1024;
  }
  action code4(bit<80> code) { md.c4 = code; }
  table feature4 {
    key = { hdr.f.f4: ternary; }
    actions = { code4; }
    size = 1024;
  }
  action code5(bit<80> code) { md.c5 = code; }
  table feature5 {
    key = { hdr.f.f5: ternary; }
    actions = { code5; }
    size = 1024;
  }
  action code6(bit<80> code) { md.c6 = code; }
  table feature6 {
    key = { hdr.f.f6: ternary; }
    actions = { code6; }
    size = 1024;
  }
  table tree {
    key = {
      md.c0: ternary;
      md.c1: ternary;
      md.c2: ternary;
      md.c3: ternary;
      md.c4: ternary;
      md.c5: ternary;
      md.c6: ternary;
    }
    actions = { predict; }
    size = 512;
  }

  apply {
    feature0.apply();
    feature1.apply();
    feature2.apply();
    feature3.apply();
    feature4.apply();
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
