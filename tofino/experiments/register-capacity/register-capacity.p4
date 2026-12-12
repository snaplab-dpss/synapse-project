#include <core.p4>
#if __TARGET_TOFINO__ == 2
#include <t2na.p4>
#else
#include <tna.p4>
#endif

// COUNT registers of ENTRIES entries each, all pinned to one stage. CELL is the entry type;
// PAIR makes the entry two CELLs.
#ifndef CELL
#define CELL bit<32>
#endif
#ifndef ENTRIES
#define ENTRIES 65536
#endif
#ifndef COUNT
#define COUNT 1
#endif

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<32> index; bit<32> a; bit<32> b; bit<32> c; bit<32> d; bit<32> e; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t {}

#ifdef PAIR
struct entry_t { CELL lo; CELL hi; }
#define BUMP value.lo = value.lo + 1; rv = value.lo
#elif defined(SET)
// One-bit registers take only plain assignments.
#define entry_t CELL
#define BUMP rv = value; value = 1
#define KEEP(dst)
#else
#define entry_t CELL
#define BUMP value = value + 1; rv = value
#endif

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t md, out ingress_intrinsic_metadata_t ig_intr_md) {
  state start {
    pkt.extract(ig_intr_md);
    pkt.advance(PORT_METADATA_SIZE);
    pkt.extract(hdr.ethernet);
    pkt.extract(hdr.v);
    transition accept;
  }
}

#ifndef KEEP
#define KEEP(dst) dst = (bit<32>)
#endif

#define REGISTER(n, dst)                                               \
  Register<entry_t, bit<32>>(ENTRIES) reg##n;                          \
  RegisterAction<entry_t, bit<32>, CELL>(reg##n) bump##n = {           \
    void apply(inout entry_t value, out CELL rv) { BUMP; }             \
  };                                                                   \
  action run##n() { KEEP(dst) bump##n.execute(hdr.v.index); }            \
  @stage(1) table t##n { actions = { run##n; } const default_action = run##n(); size = 1; }

control Ingress(inout headers_t hdr, inout metadata_t md, in ingress_intrinsic_metadata_t ig_intr_md, in ingress_intrinsic_metadata_from_parser_t ig_prsr_md,
                inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md, inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
  REGISTER(0, hdr.v.a)
#if COUNT > 1
  REGISTER(1, hdr.v.b)
#endif
#if COUNT > 2
  REGISTER(2, hdr.v.c)
#endif
#if COUNT > 3
  REGISTER(3, hdr.v.d)
#endif
#if COUNT > 4
  REGISTER(4, hdr.v.e)
#endif
  apply {
    t0.apply();
#if COUNT > 1
    t1.apply();
#endif
#if COUNT > 2
    t2.apply();
#endif
#if COUNT > 3
    t3.apply();
#endif
#if COUNT > 4
    t4.apply();
#endif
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
