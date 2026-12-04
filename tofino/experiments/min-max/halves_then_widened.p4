#include <core.p4>
#include <t2na.p4>

#define bswap16(x) (x[7:0] ++ x[15:8])

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
// Two 16-bit numbers side by side in one field, as a pair of ports is read in one chunk.
header values_h { bit<32> pair; bit<32> digest; bit<16> hit; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<16> a; bit<16> b; bit<16> low16; bit<16> high16; bit<32> low; bit<32> high; bit<16> low_key; bit<16> high_key; }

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
    md.a = (bit<16>)(bswap16(hdr.v.pair[31:16]));
    md.b = (bit<16>)(bswap16(hdr.v.pair[15:0]));
  }
  action low() { md.low16 = min(md.a, md.b); }
  action high() { md.high16 = max(md.a, md.b); }
  action widen() { md.low = (bit<32>)md.low16; md.high = (bit<32>)md.high16; }
  // The results a byte at a time, as a hash reads a key.
  action digest() { hdr.v.digest = hash.get({md.low[7:0], md.low[15:8], md.high[7:0], md.high[15:8]}); }
  action hit() { hdr.v.hit = 1; }
  table by_pair {
    key = { md.low_key: exact; md.high_key: exact; }
    actions = { hit; NoAction; }
    size = 1024;
  }
  apply {
    load();
    low();
    high();
    widen();
    md.low_key = md.low[15:0];
    md.high_key = md.high[15:0];
    by_pair.apply();
    digest();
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
