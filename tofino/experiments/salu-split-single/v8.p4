// A register executed from one place only, next to other registers that fill the stage's memory,
// so that bf-p4c may split it for lack of room (match in one stage, cells in a later one). Does a
// condition on the value it read still see it?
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
    bit<32> m5;
    bit<32> m6;
    bit<32> m7;
    bit<32> m8;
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
    Register<bit<32>, bit<16>>(65536, 0) big_a;
    Register<bit<32>, bit<16>>(65536, 0) big_b;
    Register<bit<32>, bit<16>>(65536, 0) big_c;
    Register<bit<32>, bit<16>>(65536, 0) big_d;
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_a) add_a = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 1; } };
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_b) add_b = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 2; } };
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_c) add_c = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 3; } };
    Register<bit<32>, bit<16>>(65536, 0) big_e;
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_e) add_e = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 1; } };
    Register<bit<32>, bit<16>>(65536, 0) big_f;
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_f) add_f = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 2; } };
    Register<bit<32>, bit<16>>(65536, 0) big_g;
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_g) add_g = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 3; } };
    Register<bit<32>, bit<16>>(65536, 0) big_h;
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_h) add_h = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 4; } };
    RegisterAction<bit<32>, bit<16>, bit<32>>(big_d) add_d = { void apply(inout bit<32> v, out bit<32> o) { o = v; v = v + 4; } };

    action compute_index() { meta.index = index_hash.get({hdr.ipv4.src_addr, hdr.ipv4.dst_addr}); }
    action read_and_add() { meta.count = counter_read_and_add.execute(meta.index); }
    action exec_a() { meta.m1 = add_a.execute(meta.index); }
    action exec_b() { meta.m2 = add_b.execute(meta.index); }
    action exec_c() { meta.m3 = add_c.execute(meta.index); }
    action exec_e() { meta.m5 = add_e.execute(meta.index); }
    action exec_f() { meta.m6 = add_f.execute(meta.index); }
    action exec_g() { meta.m7 = add_g.execute(meta.index); }
    action exec_h() { meta.m8 = add_h.execute(meta.index); }
    action exec_d() { meta.m4 = add_d.execute(meta.index); }

    // A chain of dependent steps: what makes the write ready several stages after the read.

    apply {
        if (hdr.ipv4.isValid()) {
            compute_index();
            exec_a();
            exec_b();
            exec_c();
            exec_d();
            exec_e();
            exec_f();
            exec_g();
            exec_h();
            read_and_add();
            if (meta.count == 1) {
                hdr.ipv4.ttl = 0xa1;
            } else if (meta.count == 3) {
                hdr.ipv4.ttl = 0xa3;
            } else {
                hdr.ipv4.ttl = meta.count[7:0];
            }
            hdr.ipv4.identification = (meta.m1 ^ meta.m2 ^ meta.m3 ^ meta.m4 ^ meta.m5 ^ meta.m6 ^ meta.m7 ^ meta.m8)[15:0];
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
