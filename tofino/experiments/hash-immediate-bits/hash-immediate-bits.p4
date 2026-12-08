// Can one action take a 32-bit hash and a 16-bit copy of it (same inputs) when each output is
// counted against the action's 32 bits of hash/RNG data? VARIANT picks the hash and the inputs:
//   1: HashAlgorithm_t.CRC32, whole fields        2: CUSTOM CRC polynomial, whole fields
//   3: CUSTOM CRC polynomial, byte slices         4: HashAlgorithm_t.CRC32, byte slices
//   5: CUSTOM, whole fields, two different polynomial objects with the same parameters
//   6: as 1, but the wide hash is only ever used through [15:0]
//   7: as 1, but the wide hash is only ever used through (bit<16>)(wide & 0xffff)
//   8: as 6, and the narrow copy is only used as a register index (NetBeacon's shape)
//   9: as 7, and the narrow copy is only used as a register index (CocoSketch's shape)
#include <core.p4>
#include <t2na.p4>

#ifndef VARIANT
#define VARIANT 1
#endif

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header ipv4_h { bit<32> a; bit<32> b; bit<32> c; bit<32> src; bit<32> dst; }
struct headers_t { ethernet_h ethernet; ipv4_h ipv4; }
struct metadata_t { bit<32> wide; bit<16> narrow; }

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t meta, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start { pkt.extract(ig_intr_md); pkt.advance(PORT_METADATA_SIZE); pkt.extract(hdr.ethernet); pkt.extract(hdr.ipv4); transition accept; }
}

control Ingress(inout headers_t hdr, inout metadata_t meta, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
#if VARIANT == 1 || VARIANT == 4
  Hash<bit<32>>(HashAlgorithm_t.CRC32) wide_hash;
  Hash<bit<16>>(HashAlgorithm_t.CRC32) narrow_hash;
#elif VARIANT == 5
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) poly_a;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) poly_b;
  Hash<bit<32>>(HashAlgorithm_t.CUSTOM, poly_a) wide_hash;
  Hash<bit<16>>(HashAlgorithm_t.CUSTOM, poly_b) narrow_hash;
#else
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) poly;
  Hash<bit<32>>(HashAlgorithm_t.CUSTOM, poly) wide_hash;
  Hash<bit<16>>(HashAlgorithm_t.CUSTOM, poly) narrow_hash;
#endif

  Register<bit<32>, bit<16>>(65536, 0) reg;
  RegisterAction<bit<32>, bit<16>, bit<32>>(reg) bump = {
    void apply(inout bit<32> value, out bit<32> out_value) { value = value + 1; out_value = value; }
  };

  action calc() {
#if VARIANT == 3 || VARIANT == 4
    meta.wide   = wide_hash.get({hdr.ipv4.src[31:24], hdr.ipv4.src[23:16], hdr.ipv4.src[15:8], hdr.ipv4.src[7:0], hdr.ipv4.dst});
    meta.narrow = narrow_hash.get({hdr.ipv4.src[31:24], hdr.ipv4.src[23:16], hdr.ipv4.src[15:8], hdr.ipv4.src[7:0], hdr.ipv4.dst});
#else
    meta.wide   = wide_hash.get({hdr.ipv4.src, hdr.ipv4.dst});
    meta.narrow = narrow_hash.get({hdr.ipv4.src, hdr.ipv4.dst});
#endif
  }

  apply {
    calc();
#if VARIANT == 6 || VARIANT == 8
    hdr.ethernet.src[15:0]  = meta.wide[15:0];
#elif VARIANT == 7 || VARIANT == 9
    hdr.ethernet.src[15:0]  = (bit<16>)(meta.wide & 0xffff);
#else
    hdr.ethernet.src[31:0]  = meta.wide;
#endif
#if VARIANT == 8 || VARIANT == 9
    hdr.ipv4.a = bump.execute(meta.narrow);
#else
    hdr.ethernet.dst[15:0]  = meta.narrow;
#endif
    ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;
  }
}

control IngressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t meta, in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md) {
  apply { pkt.emit(hdr); }
}
struct eg_headers_t {}
struct eg_metadata_t {}
parser EgressParser(packet_in pkt, out eg_headers_t hdr, out eg_metadata_t meta, out egress_intrinsic_metadata_t eg_intr_md) {
  state start { pkt.extract(eg_intr_md); transition accept; }
}
control Egress(inout eg_headers_t hdr, inout eg_metadata_t meta, in egress_intrinsic_metadata_t eg_intr_md,
               in egress_intrinsic_metadata_from_parser_t eg_prsr_md, inout egress_intrinsic_metadata_for_deparser_t eg_dprsr_md,
               inout egress_intrinsic_metadata_for_output_port_t eg_oport_md) { apply {} }
control EgressDeparser(packet_out pkt, inout eg_headers_t hdr, in eg_metadata_t meta, in egress_intrinsic_metadata_for_deparser_t eg_dprsr_md) {
  apply { pkt.emit(hdr); }
}
Pipeline(IngressParser(), Ingress(), IngressDeparser(), EgressParser(), Egress(), EgressDeparser()) pipe;
Switch(pipe) main;
