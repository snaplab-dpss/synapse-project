// Can one register action count a burst's packets and restart the count when the burst is over,
// where "over" is either a condition computed outside (the flow went quiet) or the count itself
// reaching the burst size? It reports the count the burst had before this packet.

#include <core.p4>

#if __TARGET_TOFINO__ == 2
#include <t2na.p4>
#else
#include <tna.p4>
#endif

#define BURST_PACKETS 15

header ethernet_h {
	bit<48> dst_addr;
	bit<48> src_addr;
	bit<16> ether_type;
}

struct headers_t {
	ethernet_h ethernet;
}

struct ingress_metadata_t {
	bit<1>  timed_out;
	bit<32> packets_before;
}

struct empty_header_t {}
struct empty_metadata_t {}

parser IngressParser(packet_in pkt, out headers_t hdr, out ingress_metadata_t meta, out ingress_intrinsic_metadata_t ig_intr_md) {
	state start {
		pkt.extract(ig_intr_md);
		pkt.advance(PORT_METADATA_SIZE);
		pkt.extract(hdr.ethernet);
		transition accept;
	}
}

control Ingress(
	inout headers_t hdr,
	inout ingress_metadata_t meta,
	in ingress_intrinsic_metadata_t ig_intr_md,
	in ingress_intrinsic_metadata_from_parser_t ig_prsr_md,
	inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
	inout ingress_intrinsic_metadata_for_tm_t ig_tm_md
) {
	Register<bit<32>, bit<16>>(65536, 0) packets;

	RegisterAction<bit<32>, bit<16>, bit<32>>(packets) count_packet = {
		void apply(inout bit<32> value, out bit<32> before) {
			before = value;
			if (meta.timed_out == 1 || value == BURST_PACKETS) {
				value = 1;
			} else {
				value = value + 1;
			}
		}
	};

	apply {
		meta.timed_out = hdr.ethernet.src_addr[0:0];
		meta.packets_before = count_packet.execute(hdr.ethernet.dst_addr[15:0]);
		hdr.ethernet.src_addr[31:0] = meta.packets_before;
		ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;
		ig_tm_md.bypass_egress = 1;
	}
}

control IngressDeparser(packet_out pkt, inout headers_t hdr, in ingress_metadata_t meta, in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md) {
	apply {
		pkt.emit(hdr);
	}
}

parser EgressParser(packet_in pkt, out empty_header_t hdr, out empty_metadata_t eg_md, out egress_intrinsic_metadata_t eg_intr_md) {
	state start {
		pkt.extract(eg_intr_md);
		transition accept;
	}
}

control Egress(
	inout empty_header_t hdr,
	inout empty_metadata_t eg_md,
	in egress_intrinsic_metadata_t eg_intr_md,
	in egress_intrinsic_metadata_from_parser_t eg_intr_md_from_prsr,
	inout egress_intrinsic_metadata_for_deparser_t eg_intr_dprs_md,
	inout egress_intrinsic_metadata_for_output_port_t eg_intr_oport_md
) {
	apply {}
}

control EgressDeparser(packet_out pkt, inout empty_header_t hdr, in empty_metadata_t eg_md, in egress_intrinsic_metadata_for_deparser_t eg_intr_dprs_md) {
	apply {
		pkt.emit(hdr);
	}
}

Pipeline(IngressParser(), Ingress(), IngressDeparser(), EgressParser(), Egress(), EgressDeparser()) pipe;

Switch(pipe) main;
