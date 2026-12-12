// Validates the recirculation performance model (paper appendix "Tofino Performance Prediction").
//
// Every packet from a front-panel port is recirculated once. On its first trip back, a fraction s0
// of the packets is recirculated a second time; of those, a fraction s1 a third time. Everything
// else leaves through the output port configured for the port the packet first came in on.
//
// Tofino has no modulo, so a fraction k/PERIOD is drawn with a counter that wraps every PERIOD
// packets and an exact table on its value: the k values the controller marks recirculate. Each
// level has its own counter, so s1 counts only the packets that reached the second trip.

#include <core.p4>

#if __TARGET_TOFINO__ == 2
#include <t2na.p4>
#define RECIRCULATION_PORT_0 6
#define RECIRCULATION_PORT_1 128
#define RECIRCULATION_PORT_2 256
#define RECIRCULATION_PORT_3 384
#else
#include <tna.p4>
#define RECIRCULATION_PORT_0 68
#define RECIRCULATION_PORT_1 196
#endif

// 20 makes every fraction the experiments use exact: steps of 0.1, and 0.25/0.75.
#define PERIOD 20

typedef bit<8> counter_t;

header recirc_h {
	bit<8>   times;
	bit<7>   pad;
	PortId_t in_port;
}

struct headers_t {
	recirc_h recirc;
}

struct ingress_metadata_t {
	PortId_t  recirc_port;
	PortId_t  out_port;
	counter_t counter;
	bool      recirculate;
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
		pkt.advance(PORT_METADATA_SIZE);

		// The rest of the packet is never looked at.
		transition select(ig_intr_md.ingress_port) {
			RECIRCULATION_PORT_0: parse_recirc;
			RECIRCULATION_PORT_1: parse_recirc;
#if __TARGET_TOFINO__ == 2
			RECIRCULATION_PORT_2: parse_recirc;
			RECIRCULATION_PORT_3: parse_recirc;
#endif
			default: accept;
		}
	}

	state parse_recirc {
		pkt.extract(hdr.recirc);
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
	Register<counter_t, bit<1>>(1, 0) s0_counter;
	Register<counter_t, bit<1>>(1, 0) s1_counter;

	RegisterAction<counter_t, bit<1>, counter_t>(s0_counter) s0_counter_next = {
		void apply(inout counter_t value, out counter_t out_value) {
			out_value = value;
			if (value == PERIOD - 1) {
				value = 0;
			} else {
				value = value + 1;
			}
		}
	};

	RegisterAction<counter_t, bit<1>, counter_t>(s1_counter) s1_counter_next = {
		void apply(inout counter_t value, out counter_t out_value) {
			out_value = value;
			if (value == PERIOD - 1) {
				value = 0;
			} else {
				value = value + 1;
			}
		}
	};

	// Packets leaving, by how many trips through the recirculation port they made (1..3): the
	// fractions the switch actually realized, saturated or not.
	DirectCounter<bit<64>>(CounterType_t.PACKETS) departures;

	action departed() {
		departures.count();
	}

	table departures_tbl {
		key = {
			hdr.recirc.times: exact;
		}
		actions = {
			departed;
		}
		counters = departures;
		size = 4;
	}

	action drop() {
		ig_dprsr_md.drop_ctl = 1;
	}

	// The output of a packet is decided by the port it first came in on: the controller maps
	// every input either onto one shared output or onto an output of its own.
	action set_ports(PortId_t recirc_port, PortId_t out_port) {
		meta.recirc_port = recirc_port;
		meta.out_port = out_port;
	}

	table ports_tbl {
		key = {
			hdr.recirc.in_port: exact;
		}
		actions = {
			set_ports;
		}
		size = 64;
	}

	action recirc() {
		meta.recirculate = true;
	}

	action no_recirc() {
		meta.recirculate = false;
	}

	table s0_tbl {
		key = {
			meta.counter: exact;
		}
		actions = {
			recirc;
			no_recirc;
		}
		size = PERIOD;
		const default_action = no_recirc();
	}

	table s1_tbl {
		key = {
			meta.counter: exact;
		}
		actions = {
			recirc;
			no_recirc;
		}
		size = PERIOD;
		const default_action = no_recirc();
	}

	apply {
		if (!hdr.recirc.isValid()) {
			hdr.recirc.setValid();
			hdr.recirc.times = 0;
			hdr.recirc.pad = 0;
			hdr.recirc.in_port = ig_intr_md.ingress_port;
		}

		if (!ports_tbl.apply().hit) {
			drop();
			exit;
		}

		if (hdr.recirc.times == 0) {
			meta.recirculate = true;
		} else if (hdr.recirc.times == 1) {
			meta.counter = s0_counter_next.execute(0);
			s0_tbl.apply();
		} else if (hdr.recirc.times == 2) {
			meta.counter = s1_counter_next.execute(0);
			s1_tbl.apply();
		} else {
			meta.recirculate = false;
		}

		if (meta.recirculate) {
			hdr.recirc.times = hdr.recirc.times + 1;
			ig_tm_md.ucast_egress_port = meta.recirc_port;
		} else {
			departures_tbl.apply();
			hdr.recirc.setInvalid();
			ig_tm_md.ucast_egress_port = meta.out_port;
		}

		ig_tm_md.bypass_egress = 1;
	}
}

control IngressDeparser(
	packet_out pkt,
	inout headers_t hdr,
	in ingress_metadata_t meta,
	in ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md
) {
	apply {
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
	apply {}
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
