#include <core.p4>
#include <t2na.p4>

// One register, three RegisterActions on its stateful ALU: two read a metadata operand, one does
// not. Each runs on its own path (a gateway on a header field). Synapse writes the operand right
// before the sites that read it, so on the plain read's path nothing writes it.
// VARIANT 0: the operand is written only on the paths whose action reads it (what synapse emits).
// VARIANT 1: the operand is also written on the plain read's path.
#ifndef VARIANT
#define VARIANT 0
#endif

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header data_h { bit<8> kind; bit<16> index; bit<32> x; bit<32> y; bit<32> result; }
struct headers_t { ethernet_h ethernet; data_h d; }
struct metadata_t { bit<32> operand; bit<32> value; }

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start {
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.d);
    transition accept;
  }
}

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
  Register<bit<32>, bit<16>>(65536) reg;
  RegisterAction<bit<32>, bit<16>, void>(reg) reg_write = {
    void apply(inout bit<32> value) { value = md.operand; }
  };
  RegisterAction<bit<32>, bit<16>, bit<32>>(reg) reg_read_and_add = {
    void apply(inout bit<32> value, out bit<32> rv) { rv = value; value = value + md.operand; }
  };
  RegisterAction<bit<32>, bit<16>, bit<32>>(reg) reg_read = {
    void apply(inout bit<32> value, out bit<32> rv) { rv = value; }
  };
  action do_write() { reg_write.execute(hdr.d.index); }
  action do_read_and_add() { md.value = reg_read_and_add.execute(hdr.d.index); }
  action do_read() { md.value = reg_read.execute(hdr.d.index); }

  apply {
    if (hdr.d.kind == 0) {
      md.operand = hdr.d.x;
      do_write();
    } else if (hdr.d.kind == 1) {
      md.operand = hdr.d.y;
      do_read_and_add();
    } else {
#if VARIANT == 1
      md.operand = hdr.d.x;
#endif
      do_read();
    }
    hdr.d.result = md.value;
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
