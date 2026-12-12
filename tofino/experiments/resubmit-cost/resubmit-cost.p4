// What does a second trip through the ingress pipeline cost? Every packet from a routed port goes
// back out of the port the controller maps it to, either straight away or after one resubmit
// (with or without resubmit data).
// Resubmitted packets re-enter the ingress parser without passing a port, so the only resource
// they can exhaust is the pipeline itself.

#include <core.p4>

#if __TARGET_TOFINO__ == 2
#include <t2na.p4>
#else
#include <tna.p4>
#endif

const bit<3> RESUBMIT_TYPE_BARE = 1;
const bit<3> RESUBMIT_TYPE_DATA = 2;

const MirrorType_t MIRROR_TYPE_INGRESS = 1;
const MirrorId_t MIRROR_SESSION = 1;

// As much resubmit data as the target carries: 8 bytes, and 8 more from Tofino 2 on.
header resubmit_h {
	bit<64> data;
#if __TARGET_TOFINO__ != 1
	bit<64> more_data;
#endif
}

struct headers_t {}

struct ingress_metadata_t {
	PortId_t   out_port;
	MirrorId_t mirror_session;
	resubmit_h resubmit_data;
}

struct empty_header_t {}
struct empty_metadata_t {}

parser IngressParser(
	packet_in pkt,
	out headers_t hdr,
	out ingress_metadata_t meta,
	out ingress_intrinsic_metadata_t ig_intr_md
) {
	state start {
		pkt.extract(ig_intr_md);
		// On a resubmitted packet these bits hold the resubmit data instead of the port metadata;
		// either way the packet starts after them, and neither is ever looked at.
		pkt.advance(PORT_METADATA_SIZE);
		transition accept;
	}
}

const MulticastGroupId_t BROADCAST_GROUP = 1;

control Ingress(
	inout headers_t hdr,
	inout ingress_metadata_t meta,
	in ingress_intrinsic_metadata_t ig_intr_md,
	in ingress_intrinsic_metadata_from_parser_t ig_prsr_md,
	inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
	inout ingress_intrinsic_metadata_for_tm_t ig_tm_md
) {
	action drop() {
		ig_dprsr_md.drop_ctl = 1;
	}

	action set_out_port(PortId_t out_port) {
		meta.out_port = out_port;
	}

	table ports_tbl {
		key = {
			ig_intr_md.ingress_port: exact;
		}
		actions = {
			set_out_port;
		}
		size = 64;
	}

	// Packets per pass: the controller reads how many made a first and a second trip.
	DirectCounter<bit<64>>(CounterType_t.PACKETS) passes;

	action forward() {
		passes.count();
		ig_tm_md.ucast_egress_port = meta.out_port;
		ig_tm_md.bypass_egress = 1;
	}

	// A packet that leaves and also has a copy sent to the mirror session's port, where egress
	// drops it: what an ingress mirror of every packet costs the traffic that is not mirrored.
	action forward_and_mirror() {
		passes.count();
		ig_tm_md.ucast_egress_port = meta.out_port;
		ig_dprsr_md.mirror_type = MIRROR_TYPE_INGRESS;
		meta.mirror_session = MIRROR_SESSION;
	}

	// The DUT as the traffic source: every packet is copied to the ports of a multicast group,
	// to read on its own ports how much all its pipes can emit at once. The copies pass egress.
	action broadcast() {
		passes.count();
		ig_tm_md.mcast_grp_a = BROADCAST_GROUP;
	}

	// No egress port is set, so nothing but the resubmitted copy survives this pass.
	action resubmit() {
		passes.count();
		ig_dprsr_md.resubmit_type = RESUBMIT_TYPE_BARE;
	}

	// With resubmit data, to tell whether an effect of `resubmit` comes from leaving it out.
	// (Setting drop_ctl on the first pass is not an option: on the model it cancels the resubmit.)
	action resubmit_with_data() {
		passes.count();
		meta.resubmit_data.data = 0;
#if __TARGET_TOFINO__ != 1
		meta.resubmit_data.more_data = 0;
#endif
		ig_dprsr_md.resubmit_type = RESUBMIT_TYPE_DATA;
	}

	// The controller picks the mode: a first-pass packet (resubmit_flag 0) either leaves or is
	// resubmitted; a second-pass packet always leaves.
	table passes_tbl {
		key = {
			ig_intr_md.resubmit_flag: exact;
		}
		actions = {
			forward;
			forward_and_mirror;
			broadcast;
			resubmit;
			resubmit_with_data;
		}
		counters = passes;
		size = 2;
	}

	apply {
		if (!ports_tbl.apply().hit) {
			drop();
			exit;
		}
		passes_tbl.apply();
	}
}

control IngressDeparser(
	packet_out pkt,
	inout headers_t hdr,
	in ingress_metadata_t meta,
	in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md
) {
	Resubmit() resubmit;
	Mirror() mirror;

	apply {
		if (ig_dprsr_md.mirror_type == MIRROR_TYPE_INGRESS) {
			mirror.emit(meta.mirror_session);
		}
		if (ig_dprsr_md.resubmit_type == RESUBMIT_TYPE_BARE) {
			resubmit.emit();
		} else if (ig_dprsr_md.resubmit_type == RESUBMIT_TYPE_DATA) {
			resubmit.emit(meta.resubmit_data);
		}
		pkt.emit(hdr);
	}
}

parser EgressParser(
	packet_in pkt,
	out empty_header_t hdr,
	out empty_metadata_t eg_md,
	out egress_intrinsic_metadata_t eg_intr_md
) {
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
	DirectCounter<bit<64>>(CounterType_t.PACKETS) mirrored;

	action count_and_drop() {
		mirrored.count();
		eg_intr_dprs_md.drop_ctl = 1;
	}

	// The port the mirror session sends its copies to: they are counted and go no further.
	table mirror_sink_tbl {
		key = {
			eg_intr_md.egress_port: exact;
		}
		actions = {
			count_and_drop;
		}
		counters = mirrored;
		size = 1;
	}

	apply {
		mirror_sink_tbl.apply();
	}
}

control EgressDeparser(
	packet_out pkt,
	inout empty_header_t hdr,
	in empty_metadata_t eg_md,
	in egress_intrinsic_metadata_for_deparser_t eg_intr_dprs_md
) {
	apply {
		pkt.emit(hdr);
	}
}

Pipeline(
	IngressParser(),
	Ingress(),
	IngressDeparser(),
	EgressParser(),
	Egress(),
	EgressDeparser()
) pipe;

Switch(pipe) main;
