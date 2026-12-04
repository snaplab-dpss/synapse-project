#define WIDE
// The minimum and maximum of the two 16-bit halves of one 32-bit header field (a pair of ports
// read as one chunk), emitted as synapse emits a MinMax: load the halves into 16-bit fields,
// compare at 16 bits, widen. The results leave in the IPv4 identification (min) and checksum
// (max) fields. -DSIZED adds @pa_container_size(16) on every 16-bit operand and result; -DWIDE
// puts the operands in 32-bit containers, as PHV pressure did in synthesized NetBeacon.
#include <core.p4>
#include <t2na.p4>

header ethernet_h {
    bit<48> dst_addr;
    bit<48> src_addr;
    bit<16> ether_type;
}

header ipv4_h {
    bit<8> version_ihl;
    bit<8> diffserv;
    bit<16> total_len;
    bit<16> identification;
    bit<16> flags_frag;
    bit<8> ttl;
    bit<8> protocol;
    bit<16> hdr_checksum;
    bit<32> src_addr;
    bit<32> dst_addr;
}

header ports_h {
    bit<32> data0;
}

struct headers_t {
    ethernet_h ethernet;
    ipv4_h ipv4;
    ports_h ports;
}

struct metadata_t {
    bit<16> min_a;
    bit<16> min_b;
    bit<16> min_narrow;
    bit<32> min_out;
    bit<16> max_a;
    bit<16> max_b;
    bit<16> max_narrow;
    bit<32> max_out;
}

parser IngressParser(packet_in pkt, out headers_t hdr, out metadata_t meta, out ingress_intrinsic_metadata_t ig_intr_md) {
    state start {
        pkt.extract(ig_intr_md);
        pkt.advance(PORT_METADATA_SIZE);
        pkt.extract(hdr.ethernet);
        transition select(hdr.ethernet.ether_type) {
            0x0800: parse_ipv4;
            default: accept;
        }
    }
    state parse_ipv4 {
        pkt.extract(hdr.ipv4);
        pkt.extract(hdr.ports);
        transition accept;
    }
}

#ifdef WIDE
@pa_container_size("ingress", "meta.min_a", 32)
@pa_container_size("ingress", "meta.min_b", 32)
@pa_container_size("ingress", "meta.max_a", 32)
@pa_container_size("ingress", "meta.max_b", 32)
#endif
#ifdef SIZED
@pa_container_size("ingress", "meta.min_a", 16)
@pa_container_size("ingress", "meta.min_b", 16)
@pa_container_size("ingress", "meta.min_narrow", 16)
@pa_container_size("ingress", "meta.max_a", 16)
@pa_container_size("ingress", "meta.max_b", 16)
@pa_container_size("ingress", "meta.max_narrow", 16)
#endif
control Ingress(inout headers_t hdr, inout metadata_t meta, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
    action min_load() {
        meta.min_a = hdr.ports.data0[31:16];
        meta.min_b = hdr.ports.data0[15:0];
    }
    action min_compute() { meta.min_narrow = min(meta.min_a, meta.min_b); }
    action min_widen() { meta.min_out = (bit<32>)meta.min_narrow; }
    action max_load() {
        meta.max_a = hdr.ports.data0[31:16];
        meta.max_b = hdr.ports.data0[15:0];
    }
    action max_compute() { meta.max_narrow = max(meta.max_a, meta.max_b); }
    action max_widen() { meta.max_out = (bit<32>)meta.max_narrow; }

    apply {
        if (hdr.ports.isValid()) {
            min_load();
            min_compute();
            min_widen();
            max_load();
            max_compute();
            max_widen();
            hdr.ipv4.identification = meta.min_out[15:0];
            hdr.ipv4.hdr_checksum = meta.max_out[15:0];
        }
        ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;
        ig_tm_md.bypass_egress = 1;
    }
}

control IngressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t meta, in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md) {
    apply {
        pkt.emit(hdr);
    }
}

parser EgressParser(packet_in pkt, out headers_t hdr, out metadata_t meta, out egress_intrinsic_metadata_t eg_intr_md) {
    state start {
        pkt.extract(eg_intr_md);
        transition accept;
    }
}

control Egress(inout headers_t hdr, inout metadata_t meta, in egress_intrinsic_metadata_t eg_intr_md,
               in egress_intrinsic_metadata_from_parser_t eg_prsr_md, inout egress_intrinsic_metadata_for_deparser_t eg_dprsr_md,
               inout egress_intrinsic_metadata_for_output_port_t eg_oport_md) {
    apply {}
}

control EgressDeparser(packet_out pkt, inout headers_t hdr, in metadata_t meta, in egress_intrinsic_metadata_for_deparser_t eg_dprsr_md) {
    apply {}
}

Pipeline(IngressParser(), Ingress(), IngressDeparser(), EgressParser(), Egress(), EgressDeparser()) pipe;
Switch(pipe) main;
