#include <core.p4>
#include <t2na.p4>

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h {
  bit<16> index;
  bit<8> x8; bit<16> x16; bit<32> x32;
  bit<8> r8; bit<16> r16; bit<32> r32;
}
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<8> unused; }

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
  Register<bit<8>, bit<16>>(65536, 0) reg8;
  RegisterAction<bit<8>, bit<16>, bit<8>>(reg8) update8 = {
    void apply(inout bit<8> value, out bit<8> out_value) {
      if (hdr.v.x8 > value) {
        value = hdr.v.x8;
      }
      out_value = value;
    }
  };
  action run8() { hdr.v.r8 = update8.execute(hdr.v.index); }
  Register<bit<16>, bit<16>>(65536, 0) reg16;
  RegisterAction<bit<16>, bit<16>, bit<16>>(reg16) update16 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      if (hdr.v.x16 > value) {
        value = hdr.v.x16;
      }
      out_value = value;
    }
  };
  action run16() { hdr.v.r16 = update16.execute(hdr.v.index); }
  Register<bit<32>, bit<16>>(65536, 0) reg32;
  RegisterAction<bit<32>, bit<16>, bit<32>>(reg32) update32 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      if (hdr.v.x32 > value) {
        value = hdr.v.x32;
      }
      out_value = value;
    }
  };
  action run32() { hdr.v.r32 = update32.execute(hdr.v.index); }
  apply {
    run8();
    run16();
    run32();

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
