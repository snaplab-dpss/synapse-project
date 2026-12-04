#include <core.p4>
#include <t2na.p4>

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<16> a; bit<16> b; bit<32> clock; bit<16> fine; }
// Fields side by side in one header, as a header handed to the CPU has them.
header out_h { bit<32> low; bit<8> x; bit<32> clock_copy; bit<8> y; bit<16> z; bit<32> digest; bit<32> shifted; }
struct headers_t { ethernet_h ethernet; values_h v; out_h o; }
struct metadata_t { bit<32> a; bit<32> b; bit<32> low; bit<32> clock; bit<32> low_whole; bit<32> clock_whole; }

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
  Hash<bit<32>>(HashAlgorithm_t.CRC32) hash;
  action load() {
    md.a = (bit<32>)hdr.v.a;
    md.b = (bit<32>)hdr.v.b;
    md.clock = hdr.v.clock;
  }
  action compute() { md.low = min(md.a, md.b); }
  // The field a byte at a time, and cut at a bit that is no byte boundary.
  action use_slices() {
    hdr.o.digest = hash.get({md.low[7:0], md.low[15:8]});
    hdr.o.shifted = md.clock[25:0] ++ hdr.v.fine[15:10];
  }
  action keep_whole() {
    md.low_whole = md.low;
    md.clock_whole = md.clock;
  }
  apply {
    load();
    compute();
    
    use_slices();
    hdr.o.setValid();
    @in_hash { hdr.o.low = md.low; }
    hdr.o.x = 1;
    @in_hash { hdr.o.clock_copy = md.clock; }
    hdr.o.y = 2;
    hdr.o.z = 3;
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
