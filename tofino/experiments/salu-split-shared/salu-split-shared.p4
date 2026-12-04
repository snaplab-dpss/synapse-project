// A register shared by two tables that become ready several stages apart, so that bf-p4c splits
// the early one (match in its stage, cells deferred to the late one's). Does the early table's
// read still return the cell? Variants are selected with -D (see build.sh).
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

struct headers_t {
    ethernet_h ethernet;
    ipv4_h ipv4;
}

struct metadata_t {
    bit<16> index;
    bit<16> count;
    bit<32> m1;
    bit<32> m2;
    bit<32> m3;
    bit<32> m4;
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
        transition accept;
    }
}

control Ingress(inout headers_t hdr, inout metadata_t meta, in ingress_intrinsic_metadata_t ig_intr_md,
                in ingress_intrinsic_metadata_from_parser_t ig_prsr_md, inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
                inout ingress_intrinsic_metadata_for_tm_t ig_tm_md) {
    Hash<bit<16>>(HashAlgorithm_t.CRC16) index_hash;

    Register<bit<16>, bit<16>>(65536, 0) counter;
    RegisterAction<bit<16>, bit<16>, bit<16>>(counter) counter_read_and_add = {
        void apply(inout bit<16> value, out bit<16> old) {
            old = value;
            value = value + 1;
        }
    };
    RegisterAction<bit<16>, bit<16>, void>(counter) counter_write_1 = {
        void apply(inout bit<16> value) {
            value = 1;
        }
    };

    action compute_index() { meta.index = index_hash.get({hdr.ipv4.src_addr, hdr.ipv4.dst_addr}); }
    action read_and_add() { meta.count = counter_read_and_add.execute(meta.index); }
    action write_1() { counter_write_1.execute(meta.index); }

    // A chain of dependent steps: what makes the write ready several stages after the read.
    action step1() { meta.m1 = hdr.ipv4.src_addr + hdr.ipv4.dst_addr; }
    action step2() { meta.m2 = meta.m1 ^ hdr.ipv4.dst_addr; }
    action step3() { meta.m3 = meta.m2 + meta.m1; }
    action step4() { meta.m4 = meta.m3 ^ meta.m2; }

    apply {
        if (hdr.ipv4.isValid()) {
            compute_index();
            if (hdr.ipv4.protocol == 6) {
                read_and_add();
                if (meta.count == 1) {
                    hdr.ipv4.ttl = 0xa1;
                } else if (meta.count == 3) {
                    hdr.ipv4.ttl = 0xa3;
                } else {
                    hdr.ipv4.ttl = meta.count[7:0];
                }
            } else {
                step1();
                step2();
                step3();
                step4();
                if (meta.m4 != 0) {
                    write_1();
                }
                hdr.ipv4.ttl = 0xee;
            }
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
