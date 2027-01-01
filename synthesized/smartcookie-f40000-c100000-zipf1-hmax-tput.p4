#include <core.p4>

#if __TARGET_TOFINO__ == 2
  #include <t2na.p4>
  #define CPU_PCIE_PORT 0
  #define RECIRCULATION_PORT_0 6
  #define RECIRCULATION_PORT_1 128
  #define RECIRCULATION_PORT_2 256
  #define RECIRCULATION_PORT_3 384
#else
  #include <tna.p4>
  #define CPU_PCIE_PORT 192
  #define RECIRCULATION_PORT_0 68
  #define RECIRCULATION_PORT_1 196
#endif

#define bswap32(x) (x[7:0] ++ x[15:8] ++ x[23:16] ++ x[31:24])
#define bswap16(x) (x[7:0] ++ x[15:8])

const bit<16> CUCKOO_CODE_PATH = 0xffff;

enum bit<8> cuckoo_ops_t {
  LOOKUP  = 0x00,
  UPDATE  = 0x01,
  INSERT  = 0x02,
  SWAP    = 0x03,
  DONE    = 0x04
}

enum bit<2> fwd_op_t {
  FORWARD_NF_DEV  = 0,
  FORWARD_TO_CPU  = 1,
  RECIRCULATE     = 2,
  DROP            = 3
}

header cpu_h {
  bit<16> code_path;                  // Written by the data plane
  bit<16> egress_dev;                 // Written by the control plane
  bit<8> trigger_dataplane_execution; // Written by the control plane
  // Where the packet came in, for a packet the controller hands back to be executed again: it
  // returns on the CPU port, so ingress_port_to_nf_dev no longer knows either. What the
  // recirculation header carries for the same reason. Written by the data plane.
  bit<16> ingress_dev;
  bit<16> ingress_port;
  @padding bit<24> align_0;
  bit<32> time; // The ingress clock at the hand-off, the controller's now for the packet.
  bit<64> op_lshr_457_out;

}

header recirc_h {
  bit<16> code_path;
  bit<16> ingress_port;
  bit<32> dev;


};

// The computed values' home: slots reused by live range. A real header -- valid from the start,
// carried with the packet across every pass, dropped where it leaves -- so its fields are exact
// containers: the allocator then keeps each one's slices in one container, instead of
// spreading them and running out of PHV sources.
header state_h {
  bit<32> s32_0;
  bit<32> s32_2;
  bit<32> s32_3;
  bit<32> s32_4;
  bit<32> s32_5;
  bit<32> s32_6;
}

// The chain's temporaries: header fields for the same reason, but nothing crosses a cut in
// them, so the header is valid inside a pass only and invalidated before every deparser: it
// never travels with the packet, whose bytes on the recirculation ports are the throughput.
header scratch_h {
  bit<32> s32_1;
  bit<32> s32_8;
  bit<32> s32_10;
  bit<32> s32_7;
  bit<32> s32_9;
}

header egress_state_h {
  bit<16> code_path;
  bit<32> time; // The ingress clock, ingress_mac_tstamp[47:16]: the packet's time in the egress too.
  bit<32> e32_0;
  bit<32> e32_1;
}


header cuckoo_h {
  bit<8>  op;
  bit<8>  recirc_cntr;
  bit<32> ts;
  bit<32> key;
  bit<32> val;
  bit<8>  old_op;
  bit<32> old_key;
}

header hdr0_h {
  bit<32> data0;
  bit<32> data1;
  bit<32> data2;
  bit<16> data3;
}
header hdr1_h {
  bit<32> data0;
  bit<32> data1;
  bit<8> data2;
  bit<8> data3;
  bit<16> data4;
  bit<32> data5;
  bit<32> data6;
}
header hdr2_h {
  bit<32> data0;
  bit<32> data1;
  bit<32> data2;
  bit<32> data3;
  bit<16> data4;
  bit<16> data5;
}
header hdr3_h {
  bit<16> data0;
  bit<16> data1;
  bit<32> data2;
}
header hdr4_h {
  bit<32> data0;
}


struct synapse_ingress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  cuckoo_h cuckoo;
  egress_state_h egress_state;
  scratch_h sc;
  state_h st;

  hdr0_h hdr0;
  hdr1_h hdr1;
  hdr2_h hdr2;
  hdr3_h hdr3;
  hdr4_h hdr4;

}

struct synapse_ingress_metadata_t {
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<1> shared_run_1;
  bit<1> shared_run_2;
  bit<1> shared_run_3;
  bit<32> bf_1249835474944_estimate;
  bit<8> bf_1249835474944_row_hits;
  bit<32> key_32b_0;
  bit<32> op_lshr_457_out;
  bit<16> pkt_len;
  bit<1> pc_3;
  bit<1> pc_5;
  bit<1> pc_201;
  bit<1> pc_204;
  bit<1> pc_205;
  bit<1> pc_6;
  bit<1> pc_10;
  bit<1> to_egress;

}

struct synapse_egress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  egress_state_h egress_state;
  scratch_h sc;
  state_h st;

  hdr0_h hdr0;
  hdr1_h hdr1;
  hdr2_h hdr2;

}

struct synapse_egress_metadata_t {
  bit<32> op_sub_333_out;
  bit<32> op_lshr_334_out;
  bit<32> op_add_335_out;
  bit<32> op_xor_453_out;
  bit<32> op_xor_454_out;
  bit<32> op_xor_456_out;
  bit<32> op_xor_344_out;
  bit<32> cond_operand_90_0_out;
  bool cond0;
  bit<32> hdr_val0;
  bit<8> hdr_val1;
  bit<32> op_lshr_446_out;
  bit<32> op_sub_447_out;
  bit<32> op_lshr_448_out;
  bit<32> hdr_val2;
  bit<32> hdr_val3;
  bit<8> hdr_val4;
  bit<1> redo_checksum;
  bit<16> l4_len;

}

parser TofinoIngressParser(
  packet_in pkt,
  out ingress_intrinsic_metadata_t ig_intr_md
) {
  state start {
    pkt.extract(ig_intr_md);
    transition select(ig_intr_md.resubmit_flag) {
      1: parse_resubmit;
      0: parse_port_metadata;
    }
  }

  state parse_resubmit {
    // Parse resubmitted packet here.
    transition reject;
  }

  state parse_port_metadata {
    pkt.advance(PORT_METADATA_SIZE);
    transition accept;
  }
}

parser IngressParser(
  packet_in pkt,
  out synapse_ingress_headers_t hdr,
  out synapse_ingress_metadata_t meta,
  out ingress_intrinsic_metadata_t ig_intr_md
) {
  TofinoIngressParser() tofino_parser;


  /* This is a mandatory state, required by Tofino Architecture */
  state start {
    tofino_parser.apply(pkt, ig_intr_md);

    meta.ingress_port = (bit<16>)ig_intr_md.ingress_port;
    meta.dev = 0;
    meta.leaving = 0;
    meta.time = ig_intr_md.ingress_mac_tstamp[47:16];

    transition select(ig_intr_md.ingress_port) {
      CPU_PCIE_PORT: parse_cpu;
      RECIRCULATION_PORT_0: parse_recirc;
      RECIRCULATION_PORT_1: parse_recirc;
#if __TARGET_TOFINO__ == 2
      RECIRCULATION_PORT_2: parse_recirc;
      RECIRCULATION_PORT_3: parse_recirc;
#endif
      default: parser_init;
    }
  }

  state parse_cpu {
    pkt.extract(hdr.cpu);
    pkt.extract(hdr.st);

    // A packet the controller declined re-enters the pipeline from the top, so its own headers
    // have to be parsed again -- every branch down there asks whether they are valid. It parsed
    // on the way in, or it would have been rejected before ever reaching the controller. One the
    // controller has already decided on is only forwarded, and its bytes stay payload.
    transition select(hdr.cpu.trigger_dataplane_execution) {
      8w1: parser_init;
      default: accept;
    }
  }

  state parse_recirc {
    pkt.extract(hdr.recirc);
    pkt.extract(hdr.egress_state);
    pkt.extract(hdr.st);

    transition select(hdr.recirc.code_path) {
      CUCKOO_CODE_PATH: parse_cuckoo;
      default: parser_init;
    }
  }

  state parse_cuckoo {
    pkt.extract(hdr.cuckoo);
    transition parser_init;
  }

  state parser_init {
    meta.pc_3 = 0;
    meta.pc_5 = 0;
    meta.pc_201 = 0;
    meta.pc_204 = 0;
    meta.pc_205 = 0;
    meta.pc_6 = 0;
    meta.pc_10 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_3;
  }
  state parser_3 {
    transition parser_3_0;
  }
  state parser_3_0 {
    transition select (hdr.hdr0.data3) {
      16w0x0800: parser_4;
      default: parser_230;
    }
  }
  state parser_4 {
    meta.pc_3 = 1;
    pkt.extract(hdr.hdr1);
    transition parser_5;
  }
  state parser_230 {
    transition reject;
  }
  state parser_5 {
    transition parser_5_0;
  }
  state parser_5_0 {
    transition select (hdr.hdr1.data3) {
      8w0x11: parser_201;
      default: parser_6;
    }
  }
  state parser_6 {
    meta.pc_5 = 1;
    transition parser_6_0;
  }
  state parser_6_0 {
    transition select (hdr.hdr1.data3) {
      8w0x06: parser_10;
      default: parser_9;
    }
  }
  state parser_201 {
    transition parser_202;
  }
  state parser_9 {
    meta.pc_6 = 1;
    transition accept;
  }
  state parser_10 {
    transition parser_11;
  }
  state parser_202 {
    meta.pc_201 = 1;
    pkt.extract(hdr.hdr3);
    transition parser_204;
  }
  state parser_11 {
    meta.pc_10 = 1;
    pkt.extract(hdr.hdr2);
    transition parser_192;
  }
  state parser_204 {
    transition parser_204_0;
  }
  state parser_204_0 {
    transition select (hdr.hdr3.data1) {
      16w0x15b3: parser_205;
      default: parser_221;
    }
  }
  state parser_192 {
    transition accept;
  }
  state parser_205 {
    meta.pc_204 = 1;
    transition parser_210;
  }
  state parser_221 {
    transition accept;
  }
  state parser_210 {
    pkt.extract(hdr.hdr4);
    transition parser_217;
  }
  state parser_217 {
    transition accept;
  }

}


@pa_no_overlay("egress", "eg_md.cond0")
@pa_solitary("ingress", "meta.pc_3")
@pa_solitary("ingress", "meta.pc_5")
@pa_solitary("ingress", "meta.pc_201")
@pa_solitary("ingress", "meta.pc_204")
@pa_solitary("ingress", "meta.pc_205")
@pa_solitary("ingress", "meta.pc_6")
@pa_solitary("ingress", "meta.pc_10")


control Ingress(
  inout synapse_ingress_headers_t hdr,
  inout synapse_ingress_metadata_t meta,
  in    ingress_intrinsic_metadata_t ig_intr_md,
  in    ingress_intrinsic_metadata_from_parser_t ig_prsr_md,
  inout ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md,
  inout ingress_intrinsic_metadata_for_tm_t ig_tm_md
) {
  action drop() {
    ig_dprsr_md.drop_ctl = 1;
  }
  
  action set_egress_port(bit<16> port) {
    ig_tm_md.ucast_egress_port = port[8:0];
  }

  action fwd(bit<16> port) {

    set_egress_port(port);
  }

  action fwd_to_cpu() {
    hdr.cuckoo.setInvalid();
    meta.leaving = 2;

    set_egress_port(CPU_PCIE_PORT);
  }

  action fwd_nf_dev(bit<16> port) {
    hdr.cpu.setInvalid();
    hdr.cuckoo.setInvalid();
    meta.leaving = 1;

    set_egress_port(port);
  }

  action set_ingress_dev(bit<32> nf_dev) {
    meta.dev = nf_dev;
  }

  action set_ingress_dev_from_recirculation() {
    meta.ingress_port = hdr.recirc.ingress_port;
    meta.dev = hdr.recirc.dev;
  }

  action set_ingress_dev_from_cpu() {
    meta.ingress_port = hdr.cpu.ingress_port;
    meta.dev = (bit<32>)hdr.cpu.ingress_dev;
  }

  table ingress_port_to_nf_dev {
    key = {
      meta.ingress_port: exact;
    }
    actions = {
      set_ingress_dev;
      set_ingress_dev_from_recirculation;
      set_ingress_dev_from_cpu;
    }

    size = 64;
  }

  fwd_op_t fwd_op = fwd_op_t.FORWARD_NF_DEV;
  bit<32> nf_dev = 0;
  table forwarding_tbl {
    key = {
      fwd_op: exact;
      nf_dev: ternary;
      meta.ingress_port: ternary;
    }

    actions = {
      fwd;
      fwd_nf_dev;
      fwd_to_cpu;
      drop;
    }

    size = 128;

    const default_action = drop();
  }

  action swap(inout bit<8> a, inout bit<8> b) {
    bit<8> tmp = a;
    a = b;
    b = tmp;
  }

  // Swapping two fields a byte at a time forces byte-granular PHV slicing on both of them, and a
  // field sliced that way drags its neighbours into the same container group; bf-p4c then cannot
  // satisfy the action constraints. Swap whole fields where the byte pairs make one up.
  action swap16(inout bit<16> a, inout bit<16> b) {
    bit<16> tmp = a;
    a = b;
    b = tmp;
  }

  action swap24(inout bit<24> a, inout bit<24> b) {
    bit<24> tmp = a;
    a = b;
    b = tmp;
  }

  action swap32(inout bit<32> a, inout bit<32> b) {
    bit<32> tmp = a;
    a = b;
    b = tmp;
  }

  action build_cpu_hdr(bit<16> code_path) {
    hdr.cpu.setValid();
    hdr.cpu.code_path = code_path;
    hdr.cpu.ingress_dev = meta.dev[15:0];
    hdr.cpu.ingress_port = meta.ingress_port;
    set_egress_port(CPU_PCIE_PORT);
  }

  action build_recirc_hdr(bit<16> code_path) {
    hdr.recirc.setValid();
    hdr.recirc.ingress_port = meta.ingress_port;
    hdr.recirc.dev = meta.dev;
    hdr.recirc.code_path = code_path;
  }

  action build_cuckoo_hdr(bit<32> key, bit<32> val) {
		hdr.cuckoo.setValid();
		hdr.cuckoo.recirc_cntr = 0;
		hdr.cuckoo.ts = meta.time;
		hdr.cuckoo.key = key;
		hdr.cuckoo.val = val;
	}

  Register<bit<1>,_>(1048576, 0) bf_1249835474944_row_0;
  Register<bit<1>,_>(1048576, 0) bf_1249835474944_row_1;

  action bf_1249835474944_all_rows_hit() {
    meta.bf_1249835474944_estimate = 1;
  }

  Hash<bit<20>>(HashAlgorithm_t.CRC32) bf_1249835474944_hash_0_583;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1249835474944_hash_1_583_poly; // p1
  Hash<bit<20>>(HashAlgorithm_t.CUSTOM, bf_1249835474944_hash_1_583_poly) bf_1249835474944_hash_1_583;

  RegisterAction<bit<1>, bit<20>, bit<1>>(bf_1249835474944_row_0) bf_1249835474944_row_0_read = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
    }
  };

  bit<1> bf_1249835474944_row_0_read_value;
  action bf_1249835474944_row_0_read_execute() {
    bf_1249835474944_row_0_read_value = bf_1249835474944_row_0_read.execute(bf_1249835474944_hash_0_583.get({
      hdr.hdr1.data5,
      hdr.hdr1.data6,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1249835474944_row_hits[0:0] = bf_1249835474944_row_0_read_value[0:0];
  }

  RegisterAction<bit<1>, bit<20>, bit<1>>(bf_1249835474944_row_1) bf_1249835474944_row_1_read = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
    }
  };

  bit<1> bf_1249835474944_row_1_read_value;
  action bf_1249835474944_row_1_read_execute() {
    bf_1249835474944_row_1_read_value = bf_1249835474944_row_1_read.execute(bf_1249835474944_hash_1_583.get({
      hdr.hdr1.data5,
      hdr.hdr1.data6,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1249835474944_row_hits[1:1] = bf_1249835474944_row_1_read_value[0:0];
  }

  bit<32> vector_table_1247687987200_88_get_value_param0 = 32w0;
  action vector_table_1247687987200_88_get_value(bit<32> _vector_table_1247687987200_88_get_value_param0) {
    vector_table_1247687987200_88_get_value_param0 = _vector_table_1247687987200_88_get_value_param0;
  }

  table vector_table_1247687987200_88 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1247687987200_88_get_value;
    }
    size = 2;
  }

  action compute_op_xor_303() {
    hdr.st.s32_2 = hdr.st.s32_2 ^ hdr.st.s32_0;
  }

  bit<32> vector_table_1247687987200_105_get_value_param0 = 32w0;
  action vector_table_1247687987200_105_get_value(bit<32> _vector_table_1247687987200_105_get_value_param0) {
    vector_table_1247687987200_105_get_value_param0 = _vector_table_1247687987200_105_get_value_param0;
  }

  table vector_table_1247687987200_105 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1247687987200_105_get_value;
    }
    size = 2;
  }

  action compute_rotate_left_107() {
    hdr.st.s32_0 = 32w2225785509;
    hdr.sc.s32_1 = (32w0x3b355c4b) ^ (hdr.hdr1.data5);
  }

  action compute_rotate_left_107_k() {
    hdr.st.s32_2 = 32w2862247782;
  }

  action compute_rotate_left_108() {
    hdr.st.s32_3 = hdr.sc.s32_1[23:0] ++ hdr.sc.s32_1[31:24];
    hdr.st.s32_0 = (32w0x6f66aa9a) ^ (hdr.st.s32_0);
    hdr.st.s32_4 = 32w0x5d574351 + hdr.sc.s32_1;
  }

  action compute_rotate_left_110() {
    @in_hash { hdr.st.s32_5 = hdr.st.s32_0[18:0] ++ hdr.st.s32_0[31:19]; }
    hdr.st.s32_3 = (hdr.st.s32_3) ^ (hdr.st.s32_4);
    hdr.sc.s32_1 = hdr.sc.s32_1 + hdr.st.s32_0;
  }

  action compute_rotate_left_111() {
    @in_hash { hdr.st.s32_0 = hdr.st.s32_3[24:0] ++ hdr.st.s32_3[31:25]; }
    hdr.st.s32_2 = hdr.st.s32_2 + hdr.st.s32_3;
  }

  action compute_rotate_left_111_k() {
    hdr.sc.s32_1 = (32w0x5d574351) + (hdr.sc.s32_1);
  }

  action compute_rotate_left_112() {
    hdr.st.s32_6 = hdr.sc.s32_1[15:0] ++ hdr.sc.s32_1[31:16];
    hdr.st.s32_4 = hdr.st.s32_5 ^ hdr.sc.s32_1;
    hdr.st.s32_3 = hdr.st.s32_0 ^ hdr.st.s32_2;
  }

  action compute_rotate_left_113() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[26:0] ++ hdr.st.s32_4[31:27]; }
    hdr.sc.s32_8 = hdr.st.s32_3[23:0] ++ hdr.st.s32_3[31:24];
    hdr.sc.s32_9 = (hdr.st.s32_2) + (hdr.st.s32_4);
    hdr.sc.s32_10 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_115() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_4 = (hdr.sc.s32_7) ^ (hdr.sc.s32_9);
    hdr.st.s32_3 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_116() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[18:0] ++ hdr.st.s32_4[31:19]; }
  }

  action compute_rotate_left_117() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_3[24:0] ++ hdr.st.s32_3[31:25]; }
    hdr.sc.s32_9 = (hdr.sc.s32_10) + (hdr.st.s32_4);
    hdr.st.s32_2 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_118() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_3 = hdr.sc.s32_8 ^ hdr.st.s32_2;
    hdr.st.s32_4 = hdr.sc.s32_7 ^ hdr.sc.s32_9;
  }

  action compute_op_shl_379_a() {
    hdr.st.s32_0 = hdr.hdr2.data0 >> 16;
  }

  action compute_op_shl_379_a_h1() {
    hdr.sc.s32_1 = (bit<32>)(hdr.hdr2.data0[15:0]);
  }

  action compute_op_shl_379_a_h2() {
    hdr.st.s32_2 = hdr.st.s32_2 ^ hdr.hdr1.data6;
  }

  action compute_op_shl_379() {
    hdr.st.s32_5 = hdr.st.s32_0 << 32w0x00000010;
  }

  action compute_op_or_380() {
    hdr.st.s32_5 = hdr.st.s32_5 | hdr.sc.s32_1;
  }

  action compute_op_xor_384() {
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.st.s32_5;
  }

  action compute_rotate_left_137() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[26:0] ++ hdr.st.s32_4[31:27]; }
    hdr.sc.s32_8 = hdr.st.s32_3[23:0] ++ hdr.st.s32_3[31:24];
    hdr.sc.s32_9 = (hdr.st.s32_2) + (hdr.st.s32_4);
    hdr.sc.s32_10 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_139() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_4 = (hdr.sc.s32_7) ^ (hdr.sc.s32_9);
    hdr.st.s32_3 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_140() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[18:0] ++ hdr.st.s32_4[31:19]; }
  }

  action compute_rotate_left_141() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_3[24:0] ++ hdr.st.s32_3[31:25]; }
    hdr.sc.s32_9 = (hdr.sc.s32_10) + (hdr.st.s32_4);
    hdr.st.s32_2 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_142() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_3 = hdr.sc.s32_8 ^ hdr.st.s32_2;
    hdr.st.s32_4 = hdr.sc.s32_7 ^ hdr.sc.s32_9;
  }

  action compute_op_xor_416() {
    @in_hash { hdr.st.s32_2 = hdr.st.s32_2 ^ hdr.hdr2.data1; }
  }

  Hash<bit<20>>(HashAlgorithm_t.CRC32) bf_1249835474944_hash_0_765479;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1249835474944_hash_1_765479_poly; // p1
  Hash<bit<20>>(HashAlgorithm_t.CUSTOM, bf_1249835474944_hash_1_765479_poly) bf_1249835474944_hash_1_765479;

  RegisterAction<bit<1>, bit<20>, void>(bf_1249835474944_row_0) bf_1249835474944_row_0_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1249835474944_row_0_set_to_one_execute() {
    bf_1249835474944_row_0_set_to_one.execute(bf_1249835474944_hash_0_765479.get({
      hdr.hdr1.data5,
      hdr.hdr1.data6,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
  }

  RegisterAction<bit<1>, bit<20>, void>(bf_1249835474944_row_1) bf_1249835474944_row_1_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1249835474944_row_1_set_to_one_execute() {
    bf_1249835474944_row_1_set_to_one.execute(bf_1249835474944_hash_1_765479.get({
      hdr.hdr1.data5,
      hdr.hdr1.data6,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
  }

  action compute_op_lshr_457() {
    meta.op_lshr_457_out = meta.time;
  }


  apply {
    meta.shared_run_1 = 0;
    meta.shared_run_2 = 0;
    meta.shared_run_3 = 0;
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data0[15:0] + 14;
    }
    meta.to_egress = 0;
    hdr.sc.setValid();
    hdr.st.setValid();

    ingress_port_to_nf_dev.apply();

    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {
      if (hdr.recirc.code_path == 0) {
        // EP node  354159:ArithmeticOp
        // BDD node 265:op_shl
        meta.shared_run_3 = 1;
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  356755:ArithmeticOp
        // BDD node 266:op_or
        // EP node  359648:ArithmeticOp
        // BDD node 267:op_xor
        // EP node  362840:ArithmeticOp
        // BDD node 270:op_xor
        // EP node  366043:RotateLeft
        // BDD node 40:rotate_left
        // EP node  369256:RotateLeft
        // BDD node 41:rotate_left
        // EP node  371897:RotateLeft
        // BDD node 42:rotate_left
        // EP node  374254:ArithmeticOp
        // BDD node 269:op_add
        // EP node  377208:RotateLeft
        // BDD node 43:rotate_left
        // EP node  380171:ArithmeticOp
        // BDD node 271:op_add
        // EP node  383145:RotateLeft
        // BDD node 44:rotate_left
        // EP node  386128:ArithmeticOp
        // BDD node 272:op_xor
        // EP node  389122:RotateLeft
        // BDD node 45:rotate_left
        // EP node  391827:ArithmeticOp
        // BDD node 273:op_add
        // EP node  394841:ArithmeticOp
        // BDD node 274:op_xor
        // EP node  397865:ArithmeticOp
        // BDD node 275:op_add
        // EP node  401201:ArithmeticOp
        // BDD node 276:op_xor
        // EP node  404851:ArithmeticOp
        // BDD node 278:op_xor
        // EP node  408513:RotateLeft
        // BDD node 46:rotate_left
        // EP node  412186:RotateLeft
        // BDD node 47:rotate_left
        // EP node  415260:RotateLeft
        // BDD node 48:rotate_left
        // EP node  418037:ArithmeticOp
        // BDD node 277:op_add
        // EP node  421131:RotateLeft
        // BDD node 49:rotate_left
        // EP node  424234:ArithmeticOp
        // BDD node 279:op_add
        // EP node  427348:RotateLeft
        // BDD node 50:rotate_left
        // EP node  430471:ArithmeticOp
        // BDD node 280:op_xor
        // EP node  433605:RotateLeft
        // BDD node 51:rotate_left
        // EP node  436436:ArithmeticOp
        // BDD node 281:op_add
        // EP node  439590:ArithmeticOp
        // BDD node 282:op_xor
        // EP node  442754:ArithmeticOp
        // BDD node 283:op_add
        // EP node  446244:ArithmeticOp
        // BDD node 284:op_xor
        // EP node  449428:ArithmeticOp
        // BDD node 287:op_xor
        // EP node  451985:SendToEgress
        // BDD node 285:op_add
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 1;
        hdr.egress_state.time = meta.time;
        fwd_op = fwd_op_t.RECIRCULATE;
        build_recirc_hdr(1);
      } else if (hdr.recirc.code_path == 1) {
        // EP node  538092:ArithmeticOp
        // BDD node 303:op_xor
        compute_op_xor_303();
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  544441:RotateLeft
        // BDD node 64:rotate_left
        // EP node  547983:RotateLeft
        // BDD node 65:rotate_left
        // EP node  550828:RotateLeft
        // BDD node 66:rotate_left
        // EP node  553326:ArithmeticOp
        // BDD node 305:op_add
        // EP node  556187:RotateLeft
        // BDD node 67:rotate_left
        // EP node  559055:ArithmeticOp
        // BDD node 307:op_add
        // EP node  561932:RotateLeft
        // BDD node 68:rotate_left
        // EP node  565176:ArithmeticOp
        // BDD node 308:op_xor
        // EP node  568430:RotateLeft
        // BDD node 69:rotate_left
        // EP node  571332:ArithmeticOp
        // BDD node 309:op_add
        // EP node  574604:ArithmeticOp
        // BDD node 310:op_xor
        // EP node  577885:ArithmeticOp
        // BDD node 311:op_add
        // EP node  581539:ArithmeticOp
        // BDD node 312:op_xor
        // EP node  585568:ArithmeticOp
        // BDD node 314:op_xor
        // EP node  589608:RotateLeft
        // BDD node 70:rotate_left
        // EP node  593658:RotateLeft
        // BDD node 71:rotate_left
        // EP node  596984:RotateLeft
        // BDD node 72:rotate_left
        // EP node  599950:ArithmeticOp
        // BDD node 313:op_add
        // EP node  603294:RotateLeft
        // BDD node 73:rotate_left
        // EP node  606646:ArithmeticOp
        // BDD node 315:op_add
        // EP node  610008:RotateLeft
        // BDD node 74:rotate_left
        // EP node  613378:ArithmeticOp
        // BDD node 316:op_xor
        // EP node  616758:RotateLeft
        // BDD node 75:rotate_left
        // EP node  619772:ArithmeticOp
        // BDD node 317:op_add
        // EP node  623170:ArithmeticOp
        // BDD node 318:op_xor
        // EP node  626577:ArithmeticOp
        // BDD node 319:op_add
        // EP node  630371:ArithmeticOp
        // BDD node 320:op_xor
        // EP node  634554:ArithmeticOp
        // BDD node 322:op_xor
        // EP node  638367:SendToEgress
        // BDD node 76:rotate_left
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 2;
        hdr.egress_state.time = meta.time;
        nf_dev[15:0] = bswap16(16w0x0000);
      } else if (hdr.recirc.code_path == 2) {
        // EP node  41638:ArithmeticOp
        // BDD node 379:op_shl
        meta.shared_run_3 = 1;
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  43046:ArithmeticOp
        // BDD node 380:op_or
        // EP node  44563:ArithmeticOp
        // BDD node 381:op_xor
        // EP node  45336:ArithmeticOp
        // BDD node 384:op_xor
        // EP node  46981:RotateLeft
        // BDD node 131:rotate_left
        // EP node  47769:RotateLeft
        // BDD node 132:rotate_left
        // EP node  48370:RotateLeft
        // BDD node 133:rotate_left
        // EP node  48878:ArithmeticOp
        // BDD node 383:op_add
        // EP node  49592:RotateLeft
        // BDD node 134:rotate_left
        // EP node  50312:ArithmeticOp
        // BDD node 385:op_add
        // EP node  51040:RotateLeft
        // BDD node 135:rotate_left
        // EP node  51774:ArithmeticOp
        // BDD node 386:op_xor
        // EP node  52516:RotateLeft
        // BDD node 136:rotate_left
        // EP node  53160:ArithmeticOp
        // BDD node 387:op_add
        // EP node  53916:ArithmeticOp
        // BDD node 388:op_xor
        // EP node  54679:ArithmeticOp
        // BDD node 389:op_add
        // EP node  55557:ArithmeticOp
        // BDD node 390:op_xor
        // EP node  56552:ArithmeticOp
        // BDD node 392:op_xor
        // EP node  57556:RotateLeft
        // BDD node 137:rotate_left
        // EP node  59567:RotateLeft
        // BDD node 138:rotate_left
        // EP node  60365:RotateLeft
        // BDD node 139:rotate_left
        // EP node  62074:ArithmeticOp
        // BDD node 391:op_add
        // EP node  62886:RotateLeft
        // BDD node 140:rotate_left
        // EP node  64739:ArithmeticOp
        // BDD node 393:op_add
        // EP node  65565:RotateLeft
        // BDD node 141:rotate_left
        // EP node  67450:ArithmeticOp
        // BDD node 394:op_xor
        // EP node  68290:RotateLeft
        // BDD node 142:rotate_left
        // EP node  70089:ArithmeticOp
        // BDD node 395:op_add
        // EP node  70943:ArithmeticOp
        // BDD node 396:op_xor
        // EP node  71804:ArithmeticOp
        // BDD node 397:op_add
        // EP node  72794:ArithmeticOp
        // BDD node 398:op_xor
        // EP node  73915:ArithmeticOp
        // BDD node 400:op_xor
        // EP node  74796:SendToEgress
        // BDD node 399:op_xor
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 4;
        hdr.egress_state.time = meta.time;
        fwd_op = fwd_op_t.RECIRCULATE;
        build_recirc_hdr(3);
      } else if (hdr.recirc.code_path == 3) {
        // EP node  100393:ArithmeticOp
        // BDD node 416:op_xor
        compute_op_xor_416();
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  103075:RotateLeft
        // BDD node 155:rotate_left
        // EP node  104351:RotateLeft
        // BDD node 156:rotate_left
        // EP node  105318:RotateLeft
        // BDD node 157:rotate_left
        // EP node  106131:ArithmeticOp
        // BDD node 418:op_add
        // EP node  107110:RotateLeft
        // BDD node 158:rotate_left
        // EP node  108094:ArithmeticOp
        // BDD node 420:op_add
        // EP node  109085:RotateLeft
        // BDD node 159:rotate_left
        // EP node  110246:ArithmeticOp
        // BDD node 421:op_xor
        // EP node  111415:RotateLeft
        // BDD node 160:rotate_left
        // EP node  112425:ArithmeticOp
        // BDD node 422:op_add
        // EP node  113608:ArithmeticOp
        // BDD node 423:op_xor
        // EP node  114798:ArithmeticOp
        // BDD node 424:op_add
        // EP node  116164:ArithmeticOp
        // BDD node 425:op_xor
        // EP node  117708:ArithmeticOp
        // BDD node 427:op_xor
        // EP node  119261:RotateLeft
        // BDD node 161:rotate_left
        // EP node  120822:RotateLeft
        // BDD node 162:rotate_left
        // EP node  122047:RotateLeft
        // BDD node 163:rotate_left
        // EP node  123105:ArithmeticOp
        // BDD node 426:op_add
        // EP node  124344:RotateLeft
        // BDD node 164:rotate_left
        // EP node  125589:ArithmeticOp
        // BDD node 428:op_add
        // EP node  126842:ArithmeticOp
        // BDD node 431:op_xor
        // EP node  128102:RotateLeft
        // BDD node 165:rotate_left
        // EP node  129368:ArithmeticOp
        // BDD node 429:op_xor
        // EP node  130642:RotateLeft
        // BDD node 166:rotate_left
        // EP node  131742:ArithmeticOp
        // BDD node 430:op_add
        // EP node  133030:ArithmeticOp
        // BDD node 432:op_add
        // EP node  134508:ArithmeticOp
        // BDD node 433:op_xor
        // EP node  136178:ArithmeticOp
        // BDD node 435:op_xor
        // EP node  137671:SendToEgress
        // BDD node 167:rotate_left
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 5;
        hdr.egress_state.time = meta.time;
        nf_dev[15:0] = hdr.egress_state.e32_0[15:0];
      }

    } else {
      // EP node  0:ParserExtraction
      // BDD node 2:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  5:ParserCondition
        // BDD node 3:if
        if (meta.pc_3 == 1) {
          // EP node  6:Then
          // BDD node 3:if
          // EP node  16:ParserExtraction
          // BDD node 4:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  38:ParserCondition
            // BDD node 5:if
            if (meta.pc_5 == 1) {
              // EP node  39:Then
              // BDD node 5:if
              // EP node  74:ParserCondition
              // BDD node 6:if
              if (meta.pc_6 == 1) {
                // EP node  75:Then
                // BDD node 6:if
                // EP node  812842:Forward
                // BDD node 9:FORWARD
                @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
              } else {
                // EP node  76:Else
                // BDD node 6:if
                // EP node  122:ParserCondition
                // BDD node 10:if
                if (meta.pc_10 == 1) {
                  // EP node  123:Then
                  // BDD node 10:if
                  // EP node  168:ParserExtraction
                  // BDD node 11:packet_borrow_next_chunk
                  if(hdr.hdr2.isValid()) {
                    // EP node  276:If
                    // BDD node 12:if
                    if ((16w0x0000) != (meta.dev[15:0])){
                      // EP node  277:Then
                      // BDD node 12:if
                      // EP node  389:If
                      // BDD node 13:if
                      if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[31:16][7:0])) & (32w0x00000002))){
                        // EP node  390:Then
                        // BDD node 13:if
                        // EP node  583:BloomFilterQuery
                        // BDD node 14:bf_query
                        meta.bf_1249835474944_estimate = 0;
                        meta.bf_1249835474944_row_hits = 0;
                        bf_1249835474944_row_0_read_execute();
                        bf_1249835474944_row_1_read_execute();
                        if (meta.bf_1249835474944_row_hits == 8w0x03) {
                          bf_1249835474944_all_rows_hit();
                        }
                        // EP node  1032:If
                        // BDD node 15:if
                        if ((32w0x00000000) == (meta.bf_1249835474944_estimate)){
                          // EP node  1033:Then
                          // BDD node 15:if
                          // EP node  192505:VectorTableLookup
                          // BDD node 88:vector_borrow
                          meta.key_32b_0 = 32w0x00000000;
                          vector_table_1247687987200_88.apply();
                          // EP node  197243:RotateLeft
                          // BDD node 16:rotate_left
                          compute_rotate_left_107();
                          compute_rotate_left_107_k();
                          compute_rotate_left_108();
                          compute_rotate_left_110();
                          compute_rotate_left_111();
                          compute_rotate_left_111_k();
                          compute_rotate_left_112();
                          meta.shared_run_1 = 1;
                          // EP node  202003:RotateLeft
                          // BDD node 17:rotate_left
                          // EP node  204741:RotateLeft
                          // BDD node 18:rotate_left
                          // EP node  207263:RotateLeft
                          // BDD node 19:rotate_left
                          // EP node  209795:ArithmeticOp
                          // BDD node 231:op_xor
                          // EP node  212109:ArithmeticOp
                          // BDD node 232:op_add
                          // EP node  214664:RotateLeft
                          // BDD node 20:rotate_left
                          // EP node  217229:ArithmeticOp
                          // BDD node 233:op_xor
                          // EP node  219573:ArithmeticOp
                          // BDD node 234:op_add
                          // EP node  222161:RotateLeft
                          // BDD node 21:rotate_left
                          // EP node  224525:ArithmeticOp
                          // BDD node 235:op_add
                          // EP node  227135:ArithmeticOp
                          // BDD node 236:op_xor
                          // EP node  229756:ArithmeticOp
                          // BDD node 237:op_add
                          // EP node  232626:ArithmeticOp
                          // BDD node 238:op_xor
                          // EP node  235747:ArithmeticOp
                          // BDD node 240:op_xor
                          // EP node  238881:RotateLeft
                          // BDD node 22:rotate_left
                          // EP node  242027:RotateLeft
                          // BDD node 23:rotate_left
                          // EP node  244703:RotateLeft
                          // BDD node 24:rotate_left
                          // EP node  247147:ArithmeticOp
                          // BDD node 239:op_add
                          // EP node  249845:RotateLeft
                          // BDD node 25:rotate_left
                          // EP node  252553:ArithmeticOp
                          // BDD node 241:op_add
                          // EP node  255273:RotateLeft
                          // BDD node 26:rotate_left
                          // EP node  258003:ArithmeticOp
                          // BDD node 242:op_xor
                          // EP node  260745:RotateLeft
                          // BDD node 27:rotate_left
                          // EP node  263249:ArithmeticOp
                          // BDD node 243:op_add
                          // EP node  266013:ArithmeticOp
                          // BDD node 244:op_xor
                          // EP node  268788:ArithmeticOp
                          // BDD node 245:op_add
                          // EP node  271826:ArithmeticOp
                          // BDD node 246:op_xor
                          // EP node  275129:ArithmeticOp
                          // BDD node 248:op_xor
                          // EP node  277936:SendToEgress
                          // BDD node 247:op_xor
                          meta.to_egress = 1;
                          hdr.recirc.setValid();
                          hdr.egress_state.setValid();
                          hdr.egress_state.code_path = 0;
                          hdr.egress_state.time = meta.time;
                          hdr.egress_state.e32_0 = vector_table_1247687987200_88_get_value_param0;
                          fwd_op = fwd_op_t.RECIRCULATE;
                          build_recirc_hdr(0);
                        } else {
                          // EP node  1034:Else
                          // BDD node 15:if
                          // EP node  1380:Forward
                          // BDD node 103:FORWARD
                          nf_dev[15:0] = 16w0x0000;
                        }
                      } else {
                        // EP node  391:Else
                        // BDD node 13:if
                        // EP node  1825:If
                        // BDD node 104:if
                        if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[31:16][7:0])) & (32w0x00000010))){
                          // EP node  1826:Then
                          // BDD node 104:if
                          // EP node  2546:VectorTableLookup
                          // BDD node 105:vector_borrow
                          meta.key_32b_0 = 32w0x00000000;
                          vector_table_1247687987200_105.apply();
                          // EP node  3129:Ignore
                          // BDD node 106:vector_return
                          // EP node  3452:RotateLeft
                          // BDD node 107:rotate_left
                          compute_rotate_left_107();
                          compute_rotate_left_107_k();
                          compute_rotate_left_108();
                          compute_rotate_left_110();
                          compute_rotate_left_111();
                          compute_rotate_left_111_k();
                          compute_rotate_left_112();
                          meta.shared_run_1 = 1;
                          // EP node  4074:RotateLeft
                          // BDD node 108:rotate_left
                          // EP node  4682:RotateLeft
                          // BDD node 109:rotate_left
                          // EP node  4968:RotateLeft
                          // BDD node 110:rotate_left
                          // EP node  5576:ArithmeticOp
                          // BDD node 345:op_xor
                          // EP node  5842:ArithmeticOp
                          // BDD node 346:op_add
                          // EP node  6152:RotateLeft
                          // BDD node 111:rotate_left
                          // EP node  6811:ArithmeticOp
                          // BDD node 347:op_xor
                          // EP node  7098:ArithmeticOp
                          // BDD node 348:op_add
                          // EP node  7432:RotateLeft
                          // BDD node 112:rotate_left
                          // EP node  8102:ArithmeticOp
                          // BDD node 349:op_add
                          // EP node  8452:ArithmeticOp
                          // BDD node 350:op_xor
                          // EP node  8810:ArithmeticOp
                          // BDD node 351:op_add
                          // EP node  9220:ArithmeticOp
                          // BDD node 352:op_xor
                          // EP node  9684:ArithmeticOp
                          // BDD node 354:op_xor
                          // EP node  10158:RotateLeft
                          // BDD node 113:rotate_left
                          // EP node  11064:RotateLeft
                          // BDD node 114:rotate_left
                          // EP node  11462:RotateLeft
                          // BDD node 115:rotate_left
                          // EP node  12260:ArithmeticOp
                          // BDD node 353:op_add
                          // EP node  12674:RotateLeft
                          // BDD node 116:rotate_left
                          // EP node  13554:ArithmeticOp
                          // BDD node 355:op_add
                          // EP node  13984:RotateLeft
                          // BDD node 117:rotate_left
                          // EP node  14898:ArithmeticOp
                          // BDD node 356:op_xor
                          // EP node  15344:RotateLeft
                          // BDD node 118:rotate_left
                          // EP node  16238:ArithmeticOp
                          // BDD node 357:op_add
                          // EP node  16700:ArithmeticOp
                          // BDD node 358:op_xor
                          // EP node  17170:ArithmeticOp
                          // BDD node 359:op_add
                          // EP node  17706:ArithmeticOp
                          // BDD node 360:op_xor
                          // EP node  18310:ArithmeticOp
                          // BDD node 362:op_xor
                          // EP node  18803:SendToEgress
                          // BDD node 361:op_xor
                          meta.to_egress = 1;
                          hdr.recirc.setValid();
                          hdr.egress_state.setValid();
                          hdr.egress_state.code_path = 3;
                          hdr.egress_state.time = meta.time;
                          hdr.egress_state.e32_0 = meta.dev;
                          hdr.egress_state.e32_1 = vector_table_1247687987200_105_get_value_param0;
                          fwd_op = fwd_op_t.RECIRCULATE;
                          build_recirc_hdr(2);
                        } else {
                          // EP node  1827:Else
                          // BDD node 104:if
                          // EP node  825623:Drop
                          // BDD node 187:DROP
                          fwd_op = fwd_op_t.DROP;
                        }
                      }
                    } else {
                      // EP node  278:Else
                      // BDD node 12:if
                      // EP node  742408:If
                      // BDD node 188:if
                      if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[31:16][7:0])) & (32w0x00000040))){
                        // EP node  742409:Then
                        // BDD node 188:if
                        // EP node  747528:Forward
                        // BDD node 192:FORWARD
                        @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                      } else {
                        // EP node  742410:Else
                        // BDD node 188:if
                        // EP node  765479:BloomFilterSet
                        // BDD node 193:bf_set
                        bf_1249835474944_row_0_set_to_one_execute();
                        bf_1249835474944_row_1_set_to_one_execute();
                        // EP node  771104:Drop
                        // BDD node 197:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    }
                  }
                } else {
                  // EP node  124:Else
                  // BDD node 10:if
                  // EP node  816476:ParserReject
                  // BDD node 200:DROP
                }
              }
            } else {
              // EP node  40:Else
              // BDD node 5:if
              // EP node  772399:ParserCondition
              // BDD node 201:if
              if (meta.pc_201 == 1) {
                // EP node  772400:Then
                // BDD node 201:if
                // EP node  773705:ParserExtraction
                // BDD node 202:packet_borrow_next_chunk
                if(hdr.hdr3.isValid()) {
                  // EP node  775883:If
                  // BDD node 203:if
                  if ((16w0x0000) == (meta.dev[15:0])){
                    // EP node  775884:Then
                    // BDD node 203:if
                    // EP node  777640:ParserCondition
                    // BDD node 204:if
                    if (meta.pc_204 == 1) {
                      // EP node  777641:Then
                      // BDD node 204:if
                      // EP node  779409:ParserCondition
                      // BDD node 205:if
                      if (meta.pc_205 == 1) {
                        // EP node  779410:Then
                        // BDD node 205:if
                        // EP node  830669:Forward
                        // BDD node 209:FORWARD
                        @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                      } else {
                        // EP node  779411:Else
                        // BDD node 205:if
                        // EP node  781190:ParserExtraction
                        // BDD node 210:packet_borrow_next_chunk
                        if(hdr.hdr4.isValid()) {
                          // EP node  782974:Ignore
                          // BDD node 211:vector_borrow
                          // EP node  784763:ArithmeticOp
                          // BDD node 457:op_lshr
                          compute_op_lshr_457();
                          // EP node  790584:SendToController
                          // BDD node 212:vector_return
                          fwd_op = fwd_op_t.FORWARD_TO_CPU;
                          build_cpu_hdr(0);
                          hdr.cpu.time = meta.time;
                          hdr.cpu.op_lshr_457_out = (bit<64>)meta.op_lshr_457_out;
                        }
                      }
                    } else {
                      // EP node  777642:Else
                      // BDD node 204:if
                      // EP node  828831:Forward
                      // BDD node 221:FORWARD
                      @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                    }
                  } else {
                    // EP node  775885:Else
                    // BDD node 203:if
                    // EP node  826539:Forward
                    // BDD node 225:FORWARD
                    @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                  }
                }
              } else {
                // EP node  772401:Else
                // BDD node 201:if
                // EP node  818766:Forward
                // BDD node 228:FORWARD
                @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
              }
            }
          }
        } else {
          // EP node  7:Else
          // BDD node 3:if
          // EP node  802381:ParserReject
          // BDD node 230:DROP
        }
      }

    }
    if (meta.shared_run_3 == 1) {
      compute_op_shl_379_a();
      compute_op_shl_379_a_h1();
      compute_op_shl_379_a_h2();
      compute_op_shl_379();
      compute_op_or_380();
      compute_op_xor_384();
    }
    if (meta.shared_run_1 == 1) {
      compute_rotate_left_113();
      compute_rotate_left_115();
      compute_rotate_left_116();
      compute_rotate_left_117();
      compute_rotate_left_118();
    }
    if (meta.shared_run_2 == 1) {
      compute_rotate_left_137();
      compute_rotate_left_139();
      compute_rotate_left_140();
      compute_rotate_left_141();
      compute_rotate_left_142();
    }

    forwarding_tbl.apply();
    if (meta.leaving != 0 && meta.to_egress == 0) {
      hdr.recirc.setInvalid();
      hdr.egress_state.setInvalid();
    }
    if (meta.leaving == 0) {
      hdr.cpu.setInvalid();
    }
    if (meta.leaving == 1 && meta.to_egress == 0) {
      hdr.st.setInvalid();
    }

    if (meta.to_egress == 1) {
      ig_tm_md.bypass_egress = 0;
    } else {
      ig_tm_md.bypass_egress = 1;
    }
    hdr.sc.setInvalid();

  }
}

control IngressDeparser(
  packet_out pkt,
  inout synapse_ingress_headers_t hdr,
  in    synapse_ingress_metadata_t meta,
  in    ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md
) {

  apply {
    pkt.emit(hdr);
  }
}

parser TofinoEgressParser(
  packet_in pkt,
  out egress_intrinsic_metadata_t eg_intr_md
) {
  state start {
    pkt.extract(eg_intr_md);
    transition accept;
  }
}

parser EgressParser(
  packet_in pkt,
  out synapse_egress_headers_t hdr,
  out synapse_egress_metadata_t eg_md,
  out egress_intrinsic_metadata_t eg_intr_md
) {
  TofinoEgressParser() tofino_parser;

  /* This is a mandatory state, required by Tofino Architecture */
  state start {
    tofino_parser.apply(pkt, eg_intr_md);
    eg_md.redo_checksum = 0;
    pkt.extract(hdr.recirc);
    pkt.extract(hdr.egress_state);
    pkt.extract(hdr.st);
    pkt.extract(hdr.hdr0);
    pkt.extract(hdr.hdr1);
    pkt.extract(hdr.hdr2);
    transition accept;

  }

}

control Egress(
  inout synapse_egress_headers_t hdr,
  inout synapse_egress_metadata_t eg_md,
  in    egress_intrinsic_metadata_t eg_intr_md,
  in    egress_intrinsic_metadata_from_parser_t eg_intr_md_from_prsr,
  inout egress_intrinsic_metadata_for_deparser_t ig_intr_dprs_md,
  inout egress_intrinsic_metadata_for_output_port_t eg_intr_oport_md
) {
  action swap(inout bit<8> a, inout bit<8> b) {
    bit<8> tmp = a;
    a = b;
    b = tmp;
  }

  action swap16(inout bit<16> a, inout bit<16> b) {
    bit<16> tmp = a;
    a = b;
    b = tmp;
  }

  action swap24(inout bit<24> a, inout bit<24> b) {
    bit<24> tmp = a;
    a = b;
    b = tmp;
  }

  action swap32(inout bit<32> a, inout bit<32> b) {
    bit<32> tmp = a;
    a = b;
    b = tmp;
  }


  action compute_op_add_285_b() {
    @in_hash { hdr.st.s32_0 = hdr.hdr2.data1; }
  }

  action compute_op_add_285() {
    hdr.st.s32_0 = 32w0xffffffff + hdr.st.s32_0;
  }

  action compute_op_xor_289() {
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.st.s32_0;
  }

  action compute_op_sub_333() {
    eg_md.op_sub_333_out = hdr.egress_state.time - hdr.egress_state.e32_0;
    eg_md.op_add_335_out = 32w0xffffffff + hdr.hdr2.data2;
  }

  action compute_op_lshr_334() {
    eg_md.op_lshr_334_out = eg_md.op_sub_333_out >> 32w0x0000000c;
  }

  action compute_op_xor_344() {
    eg_md.op_xor_344_out = eg_md.op_add_335_out ^ eg_md.op_xor_456_out;
  }

  action compute_cond_operand_90_0() {
    eg_md.cond_operand_90_0_out = (eg_md.op_lshr_334_out) - (eg_md.op_xor_344_out);
  }

  action hdr_val0_calc() { eg_md.hdr_val0 = (32w0xffffffff) + (hdr.hdr2.data1); }

  action hdr_val1_calc() { eg_md.hdr_val1 = (hdr.hdr2.data3[31:16][7:0]) | (8w0x40); }

  action rewrite_92() {
    hdr.hdr2.data1 = eg_md.hdr_val0;
    hdr.hdr2.data3 = 8w0x50 ++ eg_md.hdr_val1 ++ hdr.hdr2.data3[15:8] ++ hdr.hdr2.data3[7:0];
  }
  action rewrite_93() {
    hdr.hdr1.data0 = 8w0x45 ++ hdr.hdr1.data0[23:16] ++ 8w0x00 ++ 8w0x28;
  }
  action compute_rotate_left_119() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[26:0] ++ hdr.st.s32_4[31:27]; }
  }

  action compute_op_xor_361() {
    hdr.st.s32_2 = hdr.st.s32_2 ^ hdr.hdr1.data5;
  }

  action compute_op_xor_361_h1() {
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.hdr1.data6;
  }

  action compute_rotate_left_120() {
    hdr.sc.s32_8 = hdr.st.s32_3[23:0] ++ hdr.st.s32_3[31:24];
    hdr.sc.s32_9 = (hdr.st.s32_2) + (hdr.st.s32_4);
    hdr.sc.s32_10 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_121() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_4 = (hdr.sc.s32_7) ^ (hdr.sc.s32_9);
    hdr.st.s32_3 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_122() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[18:0] ++ hdr.st.s32_4[31:19]; }
  }

  action compute_rotate_left_123() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_3[24:0] ++ hdr.st.s32_3[31:25]; }
    hdr.sc.s32_9 = (hdr.sc.s32_10) + (hdr.st.s32_4);
    hdr.st.s32_2 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_124() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_4 = hdr.sc.s32_7 ^ hdr.sc.s32_9;
    hdr.st.s32_3 = hdr.sc.s32_8 ^ hdr.st.s32_2;
  }

  action compute_rotate_left_125() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[26:0] ++ hdr.st.s32_4[31:27]; }
    hdr.sc.s32_8 = hdr.st.s32_3[23:0] ++ hdr.st.s32_3[31:24];
    hdr.sc.s32_9 = (hdr.st.s32_2) + (hdr.st.s32_4);
    hdr.sc.s32_10 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_127() {
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_4 = (hdr.sc.s32_7) ^ (hdr.sc.s32_9);
    hdr.st.s32_3 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_128() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[18:0] ++ hdr.st.s32_4[31:19]; }
    hdr.sc.s32_9 = (hdr.sc.s32_10) + (hdr.st.s32_4);
    hdr.st.s32_2 = hdr.st.s32_6 + hdr.st.s32_3;
  }

  action compute_rotate_left_129() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_3[24:0] ++ hdr.st.s32_3[31:25]; }
    hdr.st.s32_6 = hdr.sc.s32_9[15:0] ++ hdr.sc.s32_9[31:16];
    hdr.st.s32_4 = hdr.sc.s32_7 ^ hdr.sc.s32_9;
  }

  action compute_op_xor_378() {
    hdr.st.s32_3 = hdr.sc.s32_8 ^ hdr.st.s32_2;
  }

  action compute_op_xor_399() {
    hdr.st.s32_2 = hdr.st.s32_2 ^ hdr.st.s32_5;
    @in_hash { hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.hdr2.data1; }
  }

  action compute_op_lshr_446() {
    eg_md.op_lshr_446_out = hdr.egress_state.time;
  }

  action compute_op_sub_447() {
    eg_md.op_sub_447_out = eg_md.op_lshr_446_out[31:0] - hdr.egress_state.e32_1;
  }

  action compute_op_lshr_448() {
    eg_md.op_lshr_448_out = eg_md.op_sub_447_out >> 32w0x0000000c;
  }

  action compute_op_add_450_b() {
    @in_hash { hdr.st.s32_5 = hdr.st.s32_3; }
  }

  action compute_op_xor_456() {
    @in_hash { eg_md.op_xor_456_out = hdr.st.s32_2 ^ hdr.st.s32_4 ^ hdr.st.s32_6 ^ hdr.st.s32_3; }
  }

  action hdr_val2_calc() { eg_md.hdr_val2 = (eg_md.op_lshr_448_out) ^ (eg_md.op_xor_456_out); }

  action hdr_val3_calc() { eg_md.hdr_val3 = (32w0x00000001) + (hdr.hdr2.data1); }

  action hdr_val4_calc() { eg_md.hdr_val4 = (hdr.hdr2.data3[31:16][7:0]) | (8w0x12); }

  action rewrite_180() {
    hdr.hdr2.data0 = hdr.hdr2.data0[15:0] ++ hdr.hdr2.data0[31:16];
    hdr.hdr2.data1 = eg_md.hdr_val2;
    hdr.hdr2.data2 = eg_md.hdr_val3;
    hdr.hdr2.data3 = 8w0x50 ++ eg_md.hdr_val4 ++ hdr.hdr2.data3[15:8] ++ hdr.hdr2.data3[7:0];
  }
  action rewrite_181() {
    swap32(hdr.hdr1.data5, hdr.hdr1.data6);
    hdr.hdr1.data0 = 8w0x45 ++ hdr.hdr1.data0[23:16] ++ 8w0x00 ++ 8w0x28;
  }
  action compute_op_xor_399_v0() {
    hdr.st.s32_2 = hdr.st.s32_2 ^ hdr.st.s32_5;
  }


  apply {
    hdr.sc.setValid();
    if (hdr.egress_state.code_path == 0 || hdr.egress_state.code_path == 1 || hdr.egress_state.code_path == 2 || hdr.egress_state.code_path == 3 || hdr.egress_state.code_path == 4 || hdr.egress_state.code_path == 5) {
      compute_rotate_left_119();
      if (hdr.egress_state.code_path == 1) {
        compute_op_xor_399_v0();
      }
      if (hdr.egress_state.code_path == 4) {
        compute_op_xor_399();
      }
      if (hdr.egress_state.code_path == 0 || hdr.egress_state.code_path == 3) {
        compute_op_xor_361();
        compute_op_xor_361_h1();
      }
      if (hdr.egress_state.code_path == 1) {
        compute_op_add_285_b();
      }
      if (hdr.egress_state.code_path == 2) {
        compute_op_sub_333();
      }
      if (hdr.egress_state.code_path == 5) {
        compute_op_lshr_446();
      }
      if (hdr.egress_state.code_path == 1) {
        compute_op_add_285();
      }
      if (hdr.egress_state.code_path == 2) {
        compute_op_lshr_334();
      }
      if (hdr.egress_state.code_path == 5) {
        compute_op_sub_447();
        compute_op_lshr_448();
      }
      if (hdr.egress_state.code_path == 1) {
        compute_op_xor_289();
      }
      compute_rotate_left_120();
      compute_rotate_left_121();
      compute_rotate_left_122();
      compute_rotate_left_123();
      compute_rotate_left_124();
      compute_rotate_left_125();
      compute_rotate_left_127();
      if (hdr.egress_state.code_path == 2 || hdr.egress_state.code_path == 5) {
        compute_op_add_450_b();
      }
      compute_rotate_left_128();
      compute_rotate_left_129();
      compute_op_xor_378();
      if (hdr.egress_state.code_path == 2 || hdr.egress_state.code_path == 5) {
        compute_op_xor_456();
      }
      if (hdr.egress_state.code_path == 5) {
        // EP node  139552:RotateLeft
        // BDD node 168:rotate_left
        // EP node  140494:RotateLeft
        // BDD node 169:rotate_left
        // EP node  141252:ArithmeticOp
        // BDD node 434:op_add
        // EP node  142204:RotateLeft
        // BDD node 170:rotate_left
        // EP node  143160:ArithmeticOp
        // BDD node 436:op_add
        // EP node  144122:RotateLeft
        // BDD node 171:rotate_left
        // EP node  145088:ArithmeticOp
        // BDD node 437:op_xor
        // EP node  146060:RotateLeft
        // BDD node 172:rotate_left
        // EP node  146842:ArithmeticOp
        // BDD node 438:op_add
        // EP node  147824:ArithmeticOp
        // BDD node 439:op_xor
        // EP node  148811:ArithmeticOp
        // BDD node 440:op_add
        // EP node  150001:ArithmeticOp
        // BDD node 441:op_xor
        // EP node  151396:ArithmeticOp
        // BDD node 443:op_xor
        // EP node  152798:RotateLeft
        // BDD node 173:rotate_left
        // EP node  154206:RotateLeft
        // BDD node 174:rotate_left
        // EP node  155218:RotateLeft
        // BDD node 175:rotate_left
        // EP node  156032:ArithmeticOp
        // BDD node 442:op_add
        // EP node  157054:RotateLeft
        // BDD node 176:rotate_left
        // EP node  158080:ArithmeticOp
        // BDD node 444:op_add
        // EP node  159112:RotateLeft
        // BDD node 177:rotate_left
        // EP node  160148:ArithmeticOp
        // BDD node 445:op_xor
        // EP node  161190:RotateLeft
        // BDD node 178:rotate_left
        // EP node  162237:ChecksumUpdate
        // BDD node 179:nf_set_rte_ipv4_udptcp_checksum
        // EP node  163079:ArithmeticOp
        // BDD node 446:op_lshr
        // EP node  165824:ArithmeticOp
        // BDD node 447:op_sub
        // EP node  168582:ArithmeticOp
        // BDD node 448:op_lshr
        // EP node  171140:ArithmeticOp
        // BDD node 449:op_xor
        // EP node  171784:ArithmeticOp
        // BDD node 450:op_add
        // EP node  174366:ArithmeticOp
        // BDD node 451:op_add
        // EP node  175016:ArithmeticOp
        // BDD node 452:op_xor
        // EP node  175669:ArithmeticOp
        // BDD node 453:op_xor
        // EP node  178287:ArithmeticOp
        // BDD node 454:op_xor
        // EP node  180698:ArithmeticOp
        // BDD node 455:op_xor
        // EP node  181140:ArithmeticOp
        // BDD node 456:op_xor
        // EP node  183573:ModifyHeader
        // BDD node 180:packet_return_chunk
        hdr_val2_calc();
        hdr_val3_calc();
        hdr_val4_calc();
        rewrite_180();
        // EP node  186017:ModifyHeader
        // BDD node 181:packet_return_chunk
        rewrite_181();
        // EP node  188919:Forward
        // BDD node 183:FORWARD
        eg_md.redo_checksum = 1;
        eg_md.l4_len = 16w20;
        hdr.recirc.setInvalid();
        hdr.egress_state.setInvalid();
        hdr.st.setInvalid();
      }
      if (hdr.egress_state.code_path == 2) {
        compute_op_xor_344();
        compute_cond_operand_90_0();
        // EP node  642962:RotateLeft
        // BDD node 77:rotate_left
        // EP node  645645:RotateLeft
        // BDD node 78:rotate_left
        // EP node  647951:ArithmeticOp
        // BDD node 321:op_add
        // EP node  650648:RotateLeft
        // BDD node 79:rotate_left
        // EP node  653351:ArithmeticOp
        // BDD node 323:op_add
        // EP node  656062:RotateLeft
        // BDD node 80:rotate_left
        // EP node  658779:ArithmeticOp
        // BDD node 324:op_xor
        // EP node  661504:RotateLeft
        // BDD node 81:rotate_left
        // EP node  663846:ArithmeticOp
        // BDD node 325:op_add
        // EP node  666585:ArithmeticOp
        // BDD node 326:op_xor
        // EP node  669331:ArithmeticOp
        // BDD node 327:op_add
        // EP node  672477:ArithmeticOp
        // BDD node 328:op_xor
        // EP node  676025:ArithmeticOp
        // BDD node 330:op_xor
        // EP node  679582:RotateLeft
        // BDD node 82:rotate_left
        // EP node  683147:RotateLeft
        // BDD node 83:rotate_left
        // EP node  685928:RotateLeft
        // BDD node 84:rotate_left
        // EP node  688318:ArithmeticOp
        // BDD node 329:op_add
        // EP node  691113:RotateLeft
        // BDD node 85:rotate_left
        // EP node  693914:ArithmeticOp
        // BDD node 331:op_add
        // EP node  696723:RotateLeft
        // BDD node 86:rotate_left
        // EP node  699538:ArithmeticOp
        // BDD node 332:op_xor
        // EP node  702361:RotateLeft
        // BDD node 87:rotate_left
        // EP node  704383:Ignore
        // BDD node 89:vector_return
        // EP node  706814:ArithmeticOp
        // BDD node 333:op_sub
        // EP node  712094:ArithmeticOp
        // BDD node 334:op_lshr
        // EP node  716980:ArithmeticOp
        // BDD node 335:op_add
        // EP node  718206:ArithmeticOp
        // BDD node 336:op_xor
        // EP node  719435:ArithmeticOp
        // BDD node 337:op_add
        // EP node  720667:ArithmeticOp
        // BDD node 338:op_add
        // EP node  721902:ArithmeticOp
        // BDD node 339:op_xor
        // EP node  723140:ArithmeticOp
        // BDD node 340:op_xor
        // EP node  724381:ArithmeticOp
        // BDD node 341:op_xor
        // EP node  725211:ArithmeticOp
        // BDD node 342:op_xor
        // EP node  726043:ArithmeticOp
        // BDD node 343:op_xor
        // EP node  726877:ArithmeticOp
        // BDD node 344:op_xor
        // EP node  731049:If
        // BDD node 90:if
        eg_md.cond0 = false;
        if ((eg_md.cond_operand_90_0_out[31:8]) == (24w0x000000)){
          if ((eg_md.cond_operand_90_0_out[7:0]) <= (8w0x02)){
            eg_md.cond0 = true;
          }
        }
        if (eg_md.cond0) {
          // EP node  731050:Then
          // BDD node 90:if
          // EP node  751780:ChecksumUpdate
          // BDD node 91:nf_set_rte_ipv4_udptcp_checksum
          // EP node  752634:ModifyHeader
          // BDD node 92:packet_return_chunk
          hdr_val0_calc();
          hdr_val1_calc();
          rewrite_92();
          // EP node  756906:ModifyHeader
          // BDD node 93:packet_return_chunk
          rewrite_93();
          // EP node  762045:Forward
          // BDD node 95:FORWARD
          eg_md.redo_checksum = 1;
          eg_md.l4_len = 16w20;
          hdr.recirc.setInvalid();
          hdr.egress_state.setInvalid();
          hdr.st.setInvalid();
        } else {
          // EP node  731051:Else
          // BDD node 90:if
          // EP node  738196:Drop
          // BDD node 99:DROP
          ig_intr_dprs_md.drop_ctl = 1;
        }
      }
    }
    hdr.sc.setInvalid();

  }
}

control EgressDeparser(
  packet_out pkt,
  inout synapse_egress_headers_t hdr,
  in    synapse_egress_metadata_t eg_md,
  in    egress_intrinsic_metadata_for_deparser_t ig_intr_dprs_md
) {
  Checksum() ipv4_checksum;
  Checksum() l4_checksum;

  apply {
    if (eg_md.redo_checksum == 1) {
      hdr.hdr1.data4 = ipv4_checksum.update({hdr.hdr1.data0, hdr.hdr1.data1, hdr.hdr1.data2, hdr.hdr1.data3, hdr.hdr1.data5, hdr.hdr1.data6});
      hdr.hdr2.data4 = l4_checksum.update({hdr.hdr1.data5, hdr.hdr1.data6, 8w0, hdr.hdr1.data3, eg_md.l4_len, hdr.hdr2.data0, hdr.hdr2.data1, hdr.hdr2.data2, hdr.hdr2.data3, hdr.hdr2.data5});
    }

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

