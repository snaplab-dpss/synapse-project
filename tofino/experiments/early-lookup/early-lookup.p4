#include <core.p4>
#include <t2na.p4>

// NetBeacon's packet tree as synapse emits it: a load of the feature keys from the transport
// header, a feature table, a tree table. The parser picks TCP or UDP and sets a flag; the tree sits
// in the branch of a register test (is this flow the slot's owner?), and the branch reads its
// prediction.
// VARIANT 0: the tree inside the register-guarded branch (what synapse emits).
// VARIANT 1: the same guard tree on the parser flag and the header's validity, applied before the
//            register test; the branch only reads the prediction.
#ifndef VARIANT
#define VARIANT 1
#endif

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header l3_h { bit<8> proto; bit<8> tos; bit<16> length; bit<32> src; bit<32> dst; bit<8> mark; }
header tcp_h { bit<8> offset; bit<16> window; }
header udp_h { bit<16> length; }
struct headers_t { ethernet_h ethernet; l3_h l3; tcp_h tcp; udp_h udp; }
struct metadata_t {
  bit<1> pc_tcp;
  bit<32> hash;
  bit<32> index;
  bit<32> owner;
  bit<16> feature;
  bit<8> code;
  bit<8> pred;
}

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start {
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    md.pc_tcp = 0;
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.l3);
    transition select(hdr.l3.proto) {
      6: parse_tcp;
      default: parse_udp;
    }
  }
  state parse_tcp {
    md.pc_tcp = 1;
    pkt.extract(hdr.tcp);
    transition accept;
  }
  state parse_udp {
    pkt.extract(hdr.udp);
    transition accept;
  }
}

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
  Hash<bit<32>>(HashAlgorithm_t.CRC32) flow_hash;
  Register<bit<32>, bit<16>>(65536) owners;
  RegisterAction<bit<32>, bit<16>, bit<32>>(owners) read_owner = {
    void apply(inout bit<32> value, out bit<32> rv) { rv = value; }
  };

  action set_hash() { md.hash = flow_hash.get({hdr.l3.src, hdr.l3.dst}); }
  action set_index() { md.index = md.hash & 0xffff; }
  action load_tcp() { md.feature = hdr.tcp.window; }
  action load_udp() { md.feature = hdr.udp.length; }
  action set_code(bit<8> code) { md.code = code; }
  action set_pred(bit<8> pred) { md.pred = pred; }
  action mark(bit<8> x) { hdr.l3.mark = x; }
  table feature_table { key = { md.feature: ternary; } actions = { set_code; } size = 256; default_action = set_code(0); }
  table tree_table { key = { md.code: ternary; } actions = { set_pred; } size = 256; default_action = set_pred(0); }
  table classify { key = { md.pred: exact; } actions = { mark; } size = 256; }

  apply {
    set_hash();
    set_index();
    md.owner = read_owner.execute((bit<16>)md.index);
#if VARIANT == 1
    if (md.pc_tcp == 1) {
      if (hdr.tcp.isValid()) { load_tcp(); feature_table.apply(); tree_table.apply(); }
    } else {
      if (hdr.udp.isValid()) { load_udp(); feature_table.apply(); tree_table.apply(); }
    }
#endif
    if (md.owner != md.hash) {
#if VARIANT == 0
      if (md.pc_tcp == 1) {
        if (hdr.tcp.isValid()) { load_tcp(); feature_table.apply(); tree_table.apply(); }
      } else {
        if (hdr.udp.isValid()) { load_udp(); feature_table.apply(); tree_table.apply(); }
      }
#endif
      classify.apply();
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
