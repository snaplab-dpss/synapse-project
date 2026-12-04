#include <core.p4>
#include <t2na.p4>

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
// `path` picks the site; each site takes the value it writes from a field of its own.
header values_h { bit<8> path; bit<16> index; bit<8> v0; bit<8> v1; bit<8> v2; bit<8> v3; bit<8> v4; bit<8> v5; bit<8> v6; bit<8> v7; bit<8> result; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<8> operand; bit<16> index; }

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
  Register<bit<8>, _>(65536, 0) cells;
  RegisterAction<bit<8>, bit<16>, void>(cells) write = { void apply(inout bit<8> value) { value = md.operand; } };
  RegisterAction<bit<8>, bit<16>, bit<8>>(cells) read = { void apply(inout bit<8> value, out bit<8> cell) { cell = value; } };
  action write_0() { write.execute(hdr.v.index); }
  action write_1() { write.execute(hdr.v.index); }
  action write_2() { write.execute(hdr.v.index); }
  action write_3() { write.execute(hdr.v.index); }
  action write_4() { write.execute(hdr.v.index); }
  action write_5() { write.execute(hdr.v.index); }
  action write_6() { write.execute(hdr.v.index); }
  action write_7() { write.execute(hdr.v.index); }
  action read_cell() { hdr.v.result = read.execute(hdr.v.index); }
  apply {
    if (hdr.v.path == 0) {
      md.operand = hdr.v.v0;
      write_0();
    } else if (hdr.v.path == 1) {
      md.operand = hdr.v.v1;
      write_1();
    } else if (hdr.v.path == 2) {
      md.operand = hdr.v.v2;
      write_2();
    } else if (hdr.v.path == 3) {
      md.operand = hdr.v.v3;
      write_3();
    } else if (hdr.v.path == 4) {
      md.operand = hdr.v.v4;
      write_4();
    } else if (hdr.v.path == 5) {
      md.operand = hdr.v.v5;
      write_5();
    } else if (hdr.v.path == 6) {
      md.operand = hdr.v.v6;
      write_6();
    } else if (hdr.v.path == 7) {
      md.operand = hdr.v.v7;
      write_7();
    } else {
      read_cell();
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
