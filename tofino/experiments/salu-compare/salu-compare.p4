#include <core.p4>
#include <t2na.p4>

// When was a flow last classified, and is that less than TIMEOUT ticks ago (ticks = ns >> 10)?
// VARIANT 0: read the time, subtract and compare after it (what synapse emitted).
// VARIANT 1: the register compares and returns a flag (constants per branch, one predicate).
// VARIANT 2: the register returns the flag and the time it holds (RegisterAction2).
// VARIANT 3: the register returns this.predicate().
// VARIANT 4: as 1, and the register also stores the current time (compare, flag, overwrite).
// VARIANT 5: as 4, plus the time it held as a second return.
#ifndef VARIANT
#define VARIANT 1
#endif

const bit<32> TIMEOUT = 250000;

header ethernet_h { bit<48> dst; bit<48> src; bit<16> type; }
header values_h { bit<16> index; bit<8> recent; bit<32> last; }
struct headers_t { ethernet_h ethernet; values_h v; }
struct metadata_t { bit<32> now; bit<32> age; bit<8> flag; bit<32> last; bit<1> diff_sign; }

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
  Register<bit<32>, bit<16>>(65536, 0) last_classified;
#if VARIANT == 0
  // Through the hash unit: copied by the ALU, the timestamp slice is unallocatable next to the
  // subtraction (PHV allocation fails).
  action set_now() { @in_hash { md.now = ig_prsr_md.global_tstamp[41:10]; } }
#else
  action set_now() { md.now = ig_prsr_md.global_tstamp[41:10]; }
#endif
#if VARIANT == 0
  RegisterAction<bit<32>, bit<16>, bit<32>>(last_classified) read = { void apply(inout bit<32> value, out bit<32> rv) { rv = value; } };
  action read_last() { md.last = read.execute(hdr.v.index); }
  action age() { md.age = md.now - md.last; }
  action diff() { md.diff_sign = (md.age - TIMEOUT)[31:31]; }
#elif VARIANT == 1
  RegisterAction<bit<32>, bit<16>, bit<8>>(last_classified) recent = {
    void apply(inout bit<32> value, out bit<8> rv) {
      if (md.now - value < TIMEOUT) { rv = 1; } else { rv = 0; }
    }
  };
  action check() { md.flag = recent.execute(hdr.v.index); }
#elif VARIANT == 2
  RegisterAction2<bit<32>, bit<16>, bit<8>, bit<32>>(last_classified) recent = {
    void apply(inout bit<32> value, out bit<8> rv, out bit<32> rv2) {
      rv2 = value;
      if (md.now - value < TIMEOUT) { rv = 1; } else { rv = 0; }
    }
  };
  action check() { md.flag = recent.execute(hdr.v.index, md.last); }
#elif VARIANT == 3
  RegisterAction<bit<32>, bit<16>, bit<8>>(last_classified) recent = {
    void apply(inout bit<32> value, out bit<8> rv) {
      bool young = md.now - value < TIMEOUT;
      rv = this.predicate(young);
    }
  };
  action check() { md.flag = recent.execute(hdr.v.index); }
#elif VARIANT == 4
  RegisterAction<bit<32>, bit<16>, bit<8>>(last_classified) recent = {
    void apply(inout bit<32> value, out bit<8> rv) {
      if (md.now - value < TIMEOUT) { rv = 1; } else { rv = 0; }
      value = md.now;
    }
  };
  action check() { md.flag = recent.execute(hdr.v.index); }
#elif VARIANT == 5
  RegisterAction2<bit<32>, bit<16>, bit<8>, bit<32>>(last_classified) recent = {
    void apply(inout bit<32> value, out bit<8> rv, out bit<32> rv2) {
      rv2 = value;
      if (md.now - value < TIMEOUT) { rv = 1; } else { rv = 0; }
      value = md.now;
    }
  };
  action check() { md.flag = recent.execute(hdr.v.index, md.last); }
#endif
  apply {
    set_now();
#if VARIANT == 0
    read_last();
    age();
    diff();
    if (md.age[31:31] == 0 && md.diff_sign == 1) { hdr.v.recent = 1; }
#elif VARIANT == 3
    check();
    if (md.flag == 2) { hdr.v.recent = 1; }
#else
    check();
    if (md.flag == 1) { hdr.v.recent = 1; }
#endif
#if VARIANT == 2 || VARIANT == 5
    hdr.v.last = md.last;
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
