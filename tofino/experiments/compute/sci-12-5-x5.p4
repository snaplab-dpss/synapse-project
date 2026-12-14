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
  bit<32> s32_1;
  bit<32> s32_3;
  bit<32> s32_4;
  bit<32> s32_5;
  bit<32> s32_6;
  bit<32> s32_7;
}

// The chain's temporaries: header fields for the same reason, but nothing crosses a cut in
// them, so the header is valid inside a pass only and invalidated before every deparser: it
// never travels with the packet, whose bytes on the recirculation ports are the throughput.
header scratch_h {
  bit<32> s32_0;
  bit<32> s32_2;
  bit<32> s32_9;
  bit<32> s32_11;
  bit<32> s32_10;
  bit<32> s32_8;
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
  bit<32> vector_reg_value0;
  bit<32> vector_reg_value1;
  bit<32> op_lshr_457_out;
  bit<32> vector_register_1247687987200_0_operand;
  bit<32> vector_reg_value2;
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
  
  action fwd(bit<16> port) {
    ig_tm_md.ucast_egress_port = port[8:0];
  }

  action fwd_to_cpu() {
    hdr.cuckoo.setInvalid();
    meta.leaving = 2;
    fwd(CPU_PCIE_PORT);
  }

  action fwd_nf_dev(bit<16> port) {
    hdr.cpu.setInvalid();
    hdr.cuckoo.setInvalid();
    meta.leaving = 1;
    fwd(port);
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
    fwd(CPU_PCIE_PORT);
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

  Hash<bit<20>>(HashAlgorithm_t.CRC32) bf_1249835474944_hash_0_4098;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1249835474944_hash_1_4098_poly; // p1
  Hash<bit<20>>(HashAlgorithm_t.CUSTOM, bf_1249835474944_hash_1_4098_poly) bf_1249835474944_hash_1_4098;

  RegisterAction<bit<1>, bit<20>, bit<1>>(bf_1249835474944_row_0) bf_1249835474944_row_0_read = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
    }
  };

  bit<1> bf_1249835474944_row_0_read_value;
  action bf_1249835474944_row_0_read_execute() {
    bf_1249835474944_row_0_read_value = bf_1249835474944_row_0_read.execute(bf_1249835474944_hash_0_4098.get({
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
    bf_1249835474944_row_1_read_value = bf_1249835474944_row_1_read.execute(bf_1249835474944_hash_1_4098.get({
      hdr.hdr1.data5,
      hdr.hdr1.data6,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1249835474944_row_hits[1:1] = bf_1249835474944_row_1_read_value[0:0];
  }

  Register<bit<32>,_>(1, 0) vector_register_1247687987200_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action compute_op_add_285_b() {
    @in_hash { hdr.st.s32_1 = hdr.hdr2.data1; }
  }

  action compute_op_add_285() {
    hdr.st.s32_1 = 32w0xffffffff + hdr.st.s32_1;
  }

  action compute_op_xor_303() {
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.st.s32_1;
  }



  action compute_rotate_left_107() {
    hdr.sc.s32_0 = 32w2225785509;
  }

  action compute_rotate_left_108_x() {
    hdr.sc.s32_2 = (32w0x3b355c4b) ^ (hdr.hdr1.data5);
  }

  action compute_rotate_left_108_x_k() {
    hdr.st.s32_3 = 32w2862247782;
  }

  action compute_rotate_left_108() {
    hdr.st.s32_4 = hdr.sc.s32_2[23:0] ++ hdr.sc.s32_2[31:24];
  }

  action compute_rotate_left_110_x() {
    hdr.sc.s32_0 = (32w0x6f66aa9a) ^ (hdr.sc.s32_0);
  }

  action compute_op_add_346() {
    hdr.st.s32_5 = 32w0x5d574351 + hdr.sc.s32_2;
  }

  action compute_rotate_left_110() {
    @in_hash { hdr.st.s32_6 = hdr.sc.s32_0[18:0] ++ hdr.sc.s32_0[31:19]; }
  }

  action compute_rotate_left_111_x() {
    hdr.st.s32_4 = (hdr.st.s32_4) ^ (hdr.st.s32_5);
  }

  action compute_op_add_348() {
    hdr.sc.s32_2 = hdr.sc.s32_2 + hdr.sc.s32_0;
  }

  action compute_rotate_left_111() {
    @in_hash { hdr.sc.s32_0 = hdr.st.s32_4[24:0] ++ hdr.st.s32_4[31:25]; }
  }

  action compute_rotate_left_112_x() {
    hdr.sc.s32_2 = (32w0x5d574351) + (hdr.sc.s32_2);
  }

  action compute_op_add_351() {
    hdr.st.s32_3 = hdr.st.s32_3 + hdr.st.s32_4;
  }

  action compute_rotate_left_112() {
    hdr.st.s32_7 = hdr.sc.s32_2[15:0] ++ hdr.sc.s32_2[31:16];
  }

  action compute_op_xor_352() {
    hdr.st.s32_5 = hdr.st.s32_6 ^ hdr.sc.s32_2;
    hdr.st.s32_4 = hdr.sc.s32_0 ^ hdr.st.s32_3;
  }

  action compute_rotate_left_113() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_5[26:0] ++ hdr.st.s32_5[31:27]; }
    hdr.sc.s32_9 = hdr.st.s32_4[23:0] ++ hdr.st.s32_4[31:24];
  }

  action compute_rotate_left_115_x() {
    hdr.sc.s32_10 = (hdr.st.s32_3) + (hdr.st.s32_5);
  }

  action compute_op_add_355() {
    hdr.sc.s32_11 = hdr.st.s32_7 + hdr.st.s32_4;
  }

  action compute_rotate_left_115() {
    hdr.sc.s32_0 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_rotate_left_116_x() {
    hdr.st.s32_7 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_117_x() {
    hdr.st.s32_5 = (hdr.sc.s32_9) ^ (hdr.sc.s32_11);
  }

  action compute_rotate_left_116() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_7[18:0] ++ hdr.st.s32_7[31:19]; }
  }

  action compute_rotate_left_117() {
    @in_hash { hdr.sc.s32_9 = hdr.st.s32_5[24:0] ++ hdr.st.s32_5[31:25]; }
  }

  action compute_rotate_left_118_x() {
    hdr.sc.s32_10 = (hdr.sc.s32_11) + (hdr.st.s32_7);
  }

  action compute_op_add_359() {
    hdr.st.s32_3 = hdr.sc.s32_0 + hdr.st.s32_5;
  }

  action compute_rotate_left_118() {
    hdr.st.s32_7 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_op_xor_360() {
    hdr.st.s32_4 = hdr.sc.s32_9 ^ hdr.st.s32_3;
    hdr.st.s32_5 = hdr.sc.s32_8 ^ hdr.sc.s32_10;
  }

  action compute_op_shl_379_a() {
    hdr.sc.s32_0 = hdr.hdr2.data0 >> 16;
  }

  action compute_op_or_380_b() {
    hdr.sc.s32_2 = (bit<32>)(hdr.hdr2.data0[15:0]);
  }

  action compute_op_shl_379() {
    hdr.st.s32_6 = hdr.sc.s32_0 << 32w0x00000010;
  }

  action compute_op_or_380() {
    hdr.st.s32_6 = hdr.st.s32_6 | hdr.sc.s32_2;
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.hdr1.data6;
  }

  action compute_op_xor_384() {
    hdr.st.s32_4 = hdr.st.s32_4 ^ hdr.st.s32_6;
  }

  action compute_rotate_left_137() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_5[26:0] ++ hdr.st.s32_5[31:27]; }
    hdr.sc.s32_9 = hdr.st.s32_4[23:0] ++ hdr.st.s32_4[31:24];
  }

  action compute_rotate_left_139_x() {
    hdr.sc.s32_10 = (hdr.st.s32_3) + (hdr.st.s32_5);
  }

  action compute_op_add_393() {
    hdr.sc.s32_11 = hdr.st.s32_7 + hdr.st.s32_4;
  }

  action compute_rotate_left_139() {
    hdr.sc.s32_0 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_rotate_left_140_x() {
    hdr.st.s32_7 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_141_x() {
    hdr.st.s32_5 = (hdr.sc.s32_9) ^ (hdr.sc.s32_11);
  }

  action compute_rotate_left_140() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_7[18:0] ++ hdr.st.s32_7[31:19]; }
  }

  action compute_rotate_left_141() {
    @in_hash { hdr.sc.s32_9 = hdr.st.s32_5[24:0] ++ hdr.st.s32_5[31:25]; }
  }

  action compute_rotate_left_142_x() {
    hdr.sc.s32_10 = (hdr.sc.s32_11) + (hdr.st.s32_7);
  }

  action compute_op_add_397() {
    hdr.st.s32_3 = hdr.sc.s32_0 + hdr.st.s32_5;
  }

  action compute_rotate_left_142() {
    hdr.st.s32_7 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_op_xor_398() {
    hdr.st.s32_4 = hdr.sc.s32_9 ^ hdr.st.s32_3;
    hdr.st.s32_5 = hdr.sc.s32_8 ^ hdr.sc.s32_10;
  }

  action compute_op_xor_416() {
    @in_hash { hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.hdr2.data1; }
  }

  Hash<bit<20>>(HashAlgorithm_t.CRC32) bf_1249835474944_hash_0_2606;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1249835474944_hash_1_2606_poly; // p1
  Hash<bit<20>>(HashAlgorithm_t.CUSTOM, bf_1249835474944_hash_1_2606_poly) bf_1249835474944_hash_1_2606;

  RegisterAction<bit<1>, bit<20>, void>(bf_1249835474944_row_0) bf_1249835474944_row_0_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1249835474944_row_0_set_to_one_execute() {
    bf_1249835474944_row_0_set_to_one.execute(bf_1249835474944_hash_0_2606.get({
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
    bf_1249835474944_row_1_set_to_one.execute(bf_1249835474944_hash_1_2606.get({
      hdr.hdr1.data5,
      hdr.hdr1.data6,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
  }

  action compute_op_lshr_457() {
    meta.op_lshr_457_out = meta.time;
  }


  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_update = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = meta.vector_register_1247687987200_0_operand;
    }
  };



  apply {
    meta.shared_run_1 = 0;
    hdr.hdr1.data5 = hdr.hdr1.data5 ^ 32w1;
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
        // EP node  129612:ArithmeticOp
        // BDD node 265:op_shl
        meta.shared_run_3 = 1;
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  132319:ArithmeticOp
        // BDD node 266:op_or
        // EP node  135441:ArithmeticOp
        // BDD node 267:op_xor
        // EP node  138986:ArithmeticOp
        // BDD node 270:op_xor
        // EP node  142173:RotateLeft
        // BDD node 40:rotate_left
        // EP node  145191:RotateLeft
        // BDD node 41:rotate_left
        // EP node  147636:RotateLeft
        // BDD node 42:rotate_left
        // EP node  150511:ArithmeticOp
        // BDD node 269:op_add
        // EP node  153417:RotateLeft
        // BDD node 43:rotate_left
        // EP node  156763:ArithmeticOp
        // BDD node 271:op_add
        // EP node  159725:RotateLeft
        // BDD node 44:rotate_left
        // EP node  162924:ArithmeticOp
        // BDD node 272:op_xor
        // EP node  165942:RotateLeft
        // BDD node 45:rotate_left
        // EP node  168987:ArithmeticOp
        // BDD node 273:op_add
        // EP node  172278:ArithmeticOp
        // BDD node 274:op_xor
        // EP node  175818:ArithmeticOp
        // BDD node 275:op_add
        // EP node  179833:ArithmeticOp
        // BDD node 276:op_xor
        // EP node  184331:ArithmeticOp
        // BDD node 278:op_xor
        // EP node  188419:RotateLeft
        // BDD node 46:rotate_left
        // EP node  192314:RotateLeft
        // BDD node 47:rotate_left
        // EP node  195556:RotateLeft
        // BDD node 48:rotate_left
        // EP node  199056:ArithmeticOp
        // BDD node 277:op_add
        // EP node  202354:RotateLeft
        // BDD node 49:rotate_left
        // EP node  206148:ArithmeticOp
        // BDD node 279:op_add
        // EP node  209502:RotateLeft
        // BDD node 50:rotate_left
        // EP node  213121:ArithmeticOp
        // BDD node 280:op_xor
        // EP node  216531:RotateLeft
        // BDD node 51:rotate_left
        // EP node  219968:ArithmeticOp
        // BDD node 281:op_add
        // EP node  223679:ArithmeticOp
        // BDD node 282:op_xor
        // EP node  227667:ArithmeticOp
        // BDD node 283:op_add
        // EP node  232186:ArithmeticOp
        // BDD node 284:op_xor
        // EP node  234978:ArithmeticOp
        // BDD node 287:op_xor
        // EP node  238542:SendToEgress
        // BDD node 286:op_xor
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 1;
        hdr.egress_state.time = meta.time;
        fwd_op = fwd_op_t.RECIRCULATE;
        build_recirc_hdr(1);
      } else if (hdr.recirc.code_path == 1) {
        // EP node  343901:ArithmeticOp
        // BDD node 303:op_xor
        compute_op_xor_303();
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  349040:RotateLeft
        // BDD node 64:rotate_left
        // EP node  353888:RotateLeft
        // BDD node 65:rotate_left
        // EP node  357797:RotateLeft
        // BDD node 66:rotate_left
        // EP node  362054:ArithmeticOp
        // BDD node 305:op_add
        // EP node  366011:RotateLeft
        // BDD node 67:rotate_left
        // EP node  370648:ArithmeticOp
        // BDD node 307:op_add
        // EP node  374985:RotateLeft
        // BDD node 68:rotate_left
        // EP node  380014:ArithmeticOp
        // BDD node 308:op_xor
        // EP node  384740:RotateLeft
        // BDD node 69:rotate_left
        // EP node  389493:ArithmeticOp
        // BDD node 309:op_add
        // EP node  394614:ArithmeticOp
        // BDD node 310:op_xor
        // EP node  400106:ArithmeticOp
        // BDD node 311:op_add
        // EP node  406317:ArithmeticOp
        // BDD node 312:op_xor
        // EP node  413255:ArithmeticOp
        // BDD node 314:op_xor
        // EP node  419539:RotateLeft
        // BDD node 70:rotate_left
        // EP node  425508:RotateLeft
        // BDD node 71:rotate_left
        // EP node  430458:RotateLeft
        // BDD node 72:rotate_left
        // EP node  435788:ArithmeticOp
        // BDD node 313:op_add
        // EP node  440794:RotateLeft
        // BDD node 73:rotate_left
        // EP node  446540:ArithmeticOp
        // BDD node 315:op_add
        // EP node  451602:RotateLeft
        // BDD node 74:rotate_left
        // EP node  457051:ArithmeticOp
        // BDD node 316:op_xor
        // EP node  462169:RotateLeft
        // BDD node 75:rotate_left
        // EP node  467314:ArithmeticOp
        // BDD node 317:op_add
        // EP node  472855:ArithmeticOp
        // BDD node 318:op_xor
        // EP node  478795:ArithmeticOp
        // BDD node 319:op_add
        // EP node  485510:ArithmeticOp
        // BDD node 320:op_xor
        // EP node  490017:ArithmeticOp
        // BDD node 322:op_xor
        // EP node  496415:SendToEgress
        // BDD node 76:rotate_left
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 2;
        hdr.egress_state.time = meta.time;
        nf_dev[15:0] = bswap16(16w0x0000);
      } else if (hdr.recirc.code_path == 2) {
        // EP node  126940:ArithmeticOp
        // BDD node 379:op_shl
        meta.shared_run_3 = 1;
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  128460:ArithmeticOp
        // BDD node 380:op_or
        // EP node  130962:ArithmeticOp
        // BDD node 381:op_xor
        // EP node  133876:ArithmeticOp
        // BDD node 384:op_xor
        // EP node  137014:RotateLeft
        // BDD node 131:rotate_left
        // EP node  140378:RotateLeft
        // BDD node 132:rotate_left
        // EP node  143578:RotateLeft
        // BDD node 133:rotate_left
        // EP node  146209:ArithmeticOp
        // BDD node 383:op_add
        // EP node  149071:RotateLeft
        // BDD node 134:rotate_left
        // EP node  151755:ArithmeticOp
        // BDD node 385:op_add
        // EP node  155086:RotateLeft
        // BDD node 135:rotate_left
        // EP node  158031:ArithmeticOp
        // BDD node 386:op_xor
        // EP node  161426:RotateLeft
        // BDD node 136:rotate_left
        // EP node  164216:ArithmeticOp
        // BDD node 387:op_add
        // EP node  167461:ArithmeticOp
        // BDD node 388:op_xor
        // EP node  170520:ArithmeticOp
        // BDD node 389:op_add
        // EP node  174044:ArithmeticOp
        // BDD node 390:op_xor
        // EP node  177821:ArithmeticOp
        // BDD node 392:op_xor
        // EP node  181854:RotateLeft
        // BDD node 137:rotate_left
        // EP node  186145:RotateLeft
        // BDD node 138:rotate_left
        // EP node  190248:RotateLeft
        // BDD node 139:rotate_left
        // EP node  193702:ArithmeticOp
        // BDD node 391:op_add
        // EP node  197187:RotateLeft
        // BDD node 140:rotate_left
        // EP node  200468:ArithmeticOp
        // BDD node 393:op_add
        // EP node  204247:RotateLeft
        // BDD node 141:rotate_left
        // EP node  207584:ArithmeticOp
        // BDD node 394:op_xor
        // EP node  211427:RotateLeft
        // BDD node 142:rotate_left
        // EP node  214581:ArithmeticOp
        // BDD node 395:op_add
        // EP node  218246:ArithmeticOp
        // BDD node 396:op_xor
        // EP node  221697:ArithmeticOp
        // BDD node 397:op_add
        // EP node  225669:ArithmeticOp
        // BDD node 398:op_xor
        // EP node  229922:ArithmeticOp
        // BDD node 400:op_xor
        // EP node  233956:SendToEgress
        // BDD node 399:op_xor
        meta.to_egress = 1;
        hdr.recirc.setValid();
        hdr.egress_state.setValid();
        hdr.egress_state.code_path = 4;
        hdr.egress_state.time = meta.time;
        fwd_op = fwd_op_t.RECIRCULATE;
        build_recirc_hdr(3);
      } else if (hdr.recirc.code_path == 3) {
        // EP node  338486:ArithmeticOp
        // BDD node 416:op_xor
        compute_op_xor_416();
        meta.shared_run_1 = 1;
        meta.shared_run_2 = 1;
        // EP node  341346:RotateLeft
        // BDD node 155:rotate_left
        // EP node  346147:RotateLeft
        // BDD node 156:rotate_left
        // EP node  351299:RotateLeft
        // BDD node 157:rotate_left
        // EP node  355516:ArithmeticOp
        // BDD node 418:op_add
        // EP node  359760:RotateLeft
        // BDD node 158:rotate_left
        // EP node  363702:ArithmeticOp
        // BDD node 420:op_add
        // EP node  368326:RotateLeft
        // BDD node 159:rotate_left
        // EP node  372648:ArithmeticOp
        // BDD node 421:op_xor
        // EP node  377662:RotateLeft
        // BDD node 160:rotate_left
        // EP node  382038:ArithmeticOp
        // BDD node 422:op_add
        // EP node  387113:ArithmeticOp
        // BDD node 423:op_xor
        // EP node  391880:ArithmeticOp
        // BDD node 424:op_add
        // EP node  397356:ArithmeticOp
        // BDD node 425:op_xor
        // EP node  403207:ArithmeticOp
        // BDD node 427:op_xor
        // EP node  409436:RotateLeft
        // BDD node 161:rotate_left
        // EP node  416045:RotateLeft
        // BDD node 162:rotate_left
        // EP node  422344:RotateLeft
        // BDD node 163:rotate_left
        // EP node  427628:ArithmeticOp
        // BDD node 426:op_add
        // EP node  432943:RotateLeft
        // BDD node 164:rotate_left
        // EP node  437932:ArithmeticOp
        // BDD node 428:op_add
        // EP node  443663:RotateLeft
        // BDD node 165:rotate_left
        // EP node  448708:ArithmeticOp
        // BDD node 429:op_xor
        // EP node  454503:RotateLeft
        // BDD node 166:rotate_left
        // EP node  459243:ArithmeticOp
        // BDD node 430:op_add
        // EP node  464738:ArithmeticOp
        // BDD node 431:op_xor
        // EP node  469897:ArithmeticOp
        // BDD node 432:op_add
        // EP node  475821:ArithmeticOp
        // BDD node 433:op_xor
        // EP node  482148:ArithmeticOp
        // BDD node 435:op_xor
        // EP node  488507:SendToEgress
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
            // EP node  56:ParserCondition
            // BDD node 5:if
            if (meta.pc_5 == 1) {
              // EP node  57:Then
              // BDD node 5:if
              // EP node  113:ParserCondition
              // BDD node 6:if
              if (meta.pc_6 == 1) {
                // EP node  114:Then
                // BDD node 6:if
                // EP node  697:Forward
                // BDD node 9:FORWARD
                @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
              } else {
                // EP node  115:Else
                // BDD node 6:if
                // EP node  278:ParserCondition
                // BDD node 10:if
                if (meta.pc_10 == 1) {
                  // EP node  279:Then
                  // BDD node 10:if
                  // EP node  1287:ParserExtraction
                  // BDD node 11:packet_borrow_next_chunk
                  if(hdr.hdr2.isValid()) {
                    // EP node  1610:If
                    // BDD node 12:if
                    if ((16w0x0000) != (meta.dev[15:0])){
                      // EP node  1611:Then
                      // BDD node 12:if
                      // EP node  2515:If
                      // BDD node 13:if
                      if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[31:16][7:0])) & (32w0x00000002))){
                        // EP node  2516:Then
                        // BDD node 13:if
                        // EP node  4098:BloomFilterQuery
                        // BDD node 14:bf_query
                        meta.bf_1249835474944_estimate = 0;
                        meta.bf_1249835474944_row_hits = 0;
                        bf_1249835474944_row_0_read_execute();
                        bf_1249835474944_row_1_read_execute();
                        if (meta.bf_1249835474944_row_hits == 8w0x03) {
                          bf_1249835474944_all_rows_hit();
                        }
                        // EP node  6123:If
                        // BDD node 15:if
                        if ((32w0x00000000) == (meta.bf_1249835474944_estimate)){
                          // EP node  6124:Then
                          // BDD node 15:if
                          // EP node  9213:VectorRegisterLookup
                          // BDD node 88:vector_borrow
                          meta.vector_reg_value0 = vector_register_1247687987200_0_read.execute(32w0x00000000);
                          // EP node  10928:Ignore
                          // BDD node 89:vector_return
                          // EP node  12696:RotateLeft
                          // BDD node 16:rotate_left
                          compute_op_add_285_b();
                          compute_rotate_left_107();
                          compute_rotate_left_108_x();
                          compute_rotate_left_108_x_k();
                          compute_op_add_285();
                          compute_rotate_left_108();
                          compute_rotate_left_110_x();
                          compute_op_add_346();
                          compute_rotate_left_110();
                          compute_rotate_left_111_x();
                          compute_op_add_348();
                          compute_rotate_left_111();
                          compute_rotate_left_112_x();
                          compute_op_add_351();
                          compute_rotate_left_112();
                          compute_op_xor_352();
                          meta.shared_run_1 = 1;
                          // EP node  14519:ArithmeticOp
                          // BDD node 285:op_add
                          // EP node  16075:RotateLeft
                          // BDD node 17:rotate_left
                          // EP node  17462:RotateLeft
                          // BDD node 18:rotate_left
                          // EP node  18667:RotateLeft
                          // BDD node 19:rotate_left
                          // EP node  19902:ArithmeticOp
                          // BDD node 231:op_xor
                          // EP node  21247:ArithmeticOp
                          // BDD node 232:op_add
                          // EP node  22548:RotateLeft
                          // BDD node 20:rotate_left
                          // EP node  23879:ArithmeticOp
                          // BDD node 233:op_xor
                          // EP node  25243:ArithmeticOp
                          // BDD node 234:op_add
                          // EP node  26640:RotateLeft
                          // BDD node 21:rotate_left
                          // EP node  28068:ArithmeticOp
                          // BDD node 235:op_add
                          // EP node  29618:ArithmeticOp
                          // BDD node 236:op_xor
                          // EP node  31293:ArithmeticOp
                          // BDD node 237:op_add
                          // EP node  33191:ArithmeticOp
                          // BDD node 238:op_xor
                          // EP node  35320:ArithmeticOp
                          // BDD node 240:op_xor
                          // EP node  37299:RotateLeft
                          // BDD node 22:rotate_left
                          // EP node  39217:RotateLeft
                          // BDD node 23:rotate_left
                          // EP node  40870:RotateLeft
                          // BDD node 24:rotate_left
                          // EP node  42657:ArithmeticOp
                          // BDD node 239:op_add
                          // EP node  44374:RotateLeft
                          // BDD node 25:rotate_left
                          // EP node  46335:ArithmeticOp
                          // BDD node 241:op_add
                          // EP node  48116:RotateLeft
                          // BDD node 26:rotate_left
                          // EP node  50038:ArithmeticOp
                          // BDD node 242:op_xor
                          // EP node  51883:RotateLeft
                          // BDD node 27:rotate_left
                          // EP node  53759:ArithmeticOp
                          // BDD node 243:op_add
                          // EP node  55785:ArithmeticOp
                          // BDD node 244:op_xor
                          // EP node  57964:ArithmeticOp
                          // BDD node 245:op_add
                          // EP node  60422:ArithmeticOp
                          // BDD node 246:op_xor
                          // EP node  61929:ArithmeticOp
                          // BDD node 248:op_xor
                          // EP node  63952:SendToEgress
                          // BDD node 247:op_xor
                          meta.to_egress = 1;
                          hdr.recirc.setValid();
                          hdr.egress_state.setValid();
                          hdr.egress_state.code_path = 0;
                          hdr.egress_state.time = meta.time;
                          hdr.egress_state.e32_0 = meta.vector_reg_value0;
                          fwd_op = fwd_op_t.RECIRCULATE;
                          build_recirc_hdr(0);
                        } else {
                          // EP node  6125:Else
                          // BDD node 15:if
                          // EP node  14736:Forward
                          // BDD node 103:FORWARD
                          nf_dev[15:0] = 16w0x0000;
                        }
                      } else {
                        // EP node  2517:Else
                        // BDD node 13:if
                        // EP node  4624:If
                        // BDD node 104:if
                        if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[31:16][7:0])) & (32w0x00000010))){
                          // EP node  4625:Then
                          // BDD node 104:if
                          // EP node  8407:VectorRegisterLookup
                          // BDD node 105:vector_borrow
                          meta.vector_reg_value1 = vector_register_1247687987200_0_read.execute(32w0x00000000);
                          // EP node  9972:Ignore
                          // BDD node 106:vector_return
                          // EP node  11773:RotateLeft
                          // BDD node 107:rotate_left
                          compute_rotate_left_107();
                          compute_rotate_left_108_x();
                          compute_rotate_left_108_x_k();
                          compute_rotate_left_108();
                          compute_rotate_left_110_x();
                          compute_op_add_346();
                          compute_rotate_left_110();
                          compute_rotate_left_111_x();
                          compute_op_add_348();
                          compute_rotate_left_111();
                          compute_rotate_left_112_x();
                          compute_op_add_351();
                          compute_rotate_left_112();
                          compute_op_xor_352();
                          meta.shared_run_1 = 1;
                          // EP node  13568:RotateLeft
                          // BDD node 108:rotate_left
                          // EP node  15291:RotateLeft
                          // BDD node 109:rotate_left
                          // EP node  16657:RotateLeft
                          // BDD node 110:rotate_left
                          // EP node  17987:ArithmeticOp
                          // BDD node 345:op_xor
                          // EP node  19280:ArithmeticOp
                          // BDD node 346:op_add
                          // EP node  20532:RotateLeft
                          // BDD node 111:rotate_left
                          // EP node  21814:ArithmeticOp
                          // BDD node 347:op_xor
                          // EP node  23209:ArithmeticOp
                          // BDD node 348:op_add
                          // EP node  24557:RotateLeft
                          // BDD node 112:rotate_left
                          // EP node  25852:ArithmeticOp
                          // BDD node 349:op_add
                          // EP node  27350:ArithmeticOp
                          // BDD node 350:op_xor
                          // EP node  28794:ArithmeticOp
                          // BDD node 351:op_add
                          // EP node  30451:ArithmeticOp
                          // BDD node 352:op_xor
                          // EP node  32237:ArithmeticOp
                          // BDD node 354:op_xor
                          // EP node  34155:RotateLeft
                          // BDD node 113:rotate_left
                          // EP node  36207:RotateLeft
                          // BDD node 114:rotate_left
                          // EP node  38203:RotateLeft
                          // BDD node 115:rotate_left
                          // EP node  39938:ArithmeticOp
                          // BDD node 353:op_add
                          // EP node  41708:RotateLeft
                          // BDD node 116:rotate_left
                          // EP node  43406:ArithmeticOp
                          // BDD node 355:op_add
                          // EP node  45350:RotateLeft
                          // BDD node 117:rotate_left
                          // EP node  47112:ArithmeticOp
                          // BDD node 356:op_xor
                          // EP node  49128:RotateLeft
                          // BDD node 118:rotate_left
                          // EP node  50843:ArithmeticOp
                          // BDD node 357:op_add
                          // EP node  52817:ArithmeticOp
                          // BDD node 358:op_xor
                          // EP node  54709:ArithmeticOp
                          // BDD node 359:op_add
                          // EP node  56870:ArithmeticOp
                          // BDD node 360:op_xor
                          // EP node  59188:ArithmeticOp
                          // BDD node 362:op_xor
                          // EP node  61419:SendToEgress
                          // BDD node 361:op_xor
                          meta.to_egress = 1;
                          hdr.recirc.setValid();
                          hdr.egress_state.setValid();
                          hdr.egress_state.code_path = 3;
                          hdr.egress_state.time = meta.time;
                          hdr.egress_state.e32_0 = meta.dev;
                          hdr.egress_state.e32_1 = meta.vector_reg_value1;
                          fwd_op = fwd_op_t.RECIRCULATE;
                          build_recirc_hdr(2);
                        } else {
                          // EP node  4626:Else
                          // BDD node 104:if
                          // EP node  13779:Drop
                          // BDD node 187:DROP
                          fwd_op = fwd_op_t.DROP;
                        }
                      }
                    } else {
                      // EP node  1612:Else
                      // BDD node 12:if
                      // EP node  1818:If
                      // BDD node 188:if
                      if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[31:16][7:0])) & (32w0x00000040))){
                        // EP node  1819:Then
                        // BDD node 188:if
                        // EP node  6803:Forward
                        // BDD node 192:FORWARD
                        @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                      } else {
                        // EP node  1820:Else
                        // BDD node 188:if
                        // EP node  2606:BloomFilterSet
                        // BDD node 193:bf_set
                        bf_1249835474944_row_0_set_to_one_execute();
                        bf_1249835474944_row_1_set_to_one_execute();
                        // EP node  3213:Drop
                        // BDD node 197:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    }
                  }
                } else {
                  // EP node  280:Else
                  // BDD node 10:if
                  // EP node  1101:ParserReject
                  // BDD node 200:DROP
                }
              }
            } else {
              // EP node  58:Else
              // BDD node 5:if
              // EP node  165:ParserCondition
              // BDD node 201:if
              if (meta.pc_201 == 1) {
                // EP node  166:Then
                // BDD node 201:if
                // EP node  336:ParserExtraction
                // BDD node 202:packet_borrow_next_chunk
                if(hdr.hdr3.isValid()) {
                  // EP node  556:If
                  // BDD node 203:if
                  if ((16w0x0000) == (meta.dev[15:0])){
                    // EP node  557:Then
                    // BDD node 203:if
                    // EP node  1425:ParserCondition
                    // BDD node 204:if
                    if (meta.pc_204 == 1) {
                      // EP node  1426:Then
                      // BDD node 204:if
                      // EP node  2270:ParserCondition
                      // BDD node 205:if
                      if (meta.pc_205 == 1) {
                        // EP node  2271:Then
                        // BDD node 205:if
                        // EP node  6917:Forward
                        // BDD node 209:FORWARD
                        @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                      } else {
                        // EP node  2272:Else
                        // BDD node 205:if
                        // EP node  3634:ParserExtraction
                        // BDD node 210:packet_borrow_next_chunk
                        if(hdr.hdr4.isValid()) {
                          // EP node  5097:Ignore
                          // BDD node 211:vector_borrow
                          // EP node  6632:ArithmeticOp
                          // BDD node 457:op_lshr
                          compute_op_lshr_457();
                          // EP node  6976:VectorRegisterModify
                          // BDD node 212:vector_return
                          meta.vector_register_1247687987200_0_operand = (meta.op_lshr_457_out[31:0]) - (hdr.hdr4.data0);
                          meta.vector_reg_value2 = vector_register_1247687987200_0_update.execute(32w0x00000000);
                          // EP node  7933:Drop
                          // BDD node 217:DROP
                          fwd_op = fwd_op_t.DROP;
                        }
                      }
                    } else {
                      // EP node  1427:Else
                      // BDD node 204:if
                      // EP node  2157:Forward
                      // BDD node 221:FORWARD
                      @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                    }
                  } else {
                    // EP node  558:Else
                    // BDD node 203:if
                    // EP node  1233:Forward
                    // BDD node 225:FORWARD
                    @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
                  }
                }
              } else {
                // EP node  167:Else
                // BDD node 201:if
                // EP node  745:Forward
                // BDD node 228:FORWARD
                @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data6[31:24]); }
              }
            }
          }
        } else {
          // EP node  7:Else
          // BDD node 3:if
          // EP node  84:ParserReject
          // BDD node 230:DROP
        }
      }

    }
    if (meta.shared_run_3 == 1) {
      compute_op_shl_379_a();
      compute_op_or_380_b();
      compute_op_shl_379();
      compute_op_or_380();
      compute_op_xor_384();
    }
    if (meta.shared_run_1 == 1) {
      compute_rotate_left_113();
      compute_rotate_left_115_x();
      compute_op_add_355();
      compute_rotate_left_115();
      compute_rotate_left_116_x();
      compute_rotate_left_117_x();
      compute_rotate_left_116();
      compute_rotate_left_117();
      compute_rotate_left_118_x();
      compute_op_add_359();
      compute_rotate_left_118();
      compute_op_xor_360();
    }
    if (meta.shared_run_2 == 1) {
      compute_rotate_left_137();
      compute_rotate_left_139_x();
      compute_op_add_393();
      compute_rotate_left_139();
      compute_rotate_left_140_x();
      compute_rotate_left_141_x();
      compute_rotate_left_140();
      compute_rotate_left_141();
      compute_rotate_left_142_x();
      compute_op_add_397();
      compute_rotate_left_142();
      compute_op_xor_398();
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


  action compute_op_xor_289() {
    hdr.st.s32_4 = hdr.st.s32_4 ^ hdr.st.s32_1;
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
  action compute_op_xor_361() {
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.hdr1.data5;
  }

  action compute_op_xor_364() {
    hdr.st.s32_4 = hdr.st.s32_4 ^ hdr.hdr1.data6;
  }

  action compute_rotate_left_121_x() {
    hdr.sc.s32_10 = (hdr.st.s32_3) + (hdr.st.s32_5);
  }

  action compute_rotate_left_121() {
    hdr.sc.s32_0 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_op_add_365() {
    hdr.sc.s32_11 = hdr.st.s32_7 + hdr.st.s32_4;
  }

  action compute_rotate_left_119() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_5[26:0] ++ hdr.st.s32_5[31:27]; }
    hdr.sc.s32_9 = hdr.st.s32_4[23:0] ++ hdr.st.s32_4[31:24];
  }

  action compute_rotate_left_122_x() {
    hdr.st.s32_7 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_123_x() {
    hdr.st.s32_5 = (hdr.sc.s32_9) ^ (hdr.sc.s32_11);
  }

  action compute_rotate_left_122() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_7[18:0] ++ hdr.st.s32_7[31:19]; }
  }

  action compute_rotate_left_123() {
    @in_hash { hdr.sc.s32_9 = hdr.st.s32_5[24:0] ++ hdr.st.s32_5[31:25]; }
  }

  action compute_rotate_left_124_x() {
    hdr.sc.s32_10 = (hdr.sc.s32_11) + (hdr.st.s32_7);
  }

  action compute_op_add_369() {
    hdr.st.s32_3 = hdr.sc.s32_0 + hdr.st.s32_5;
  }

  action compute_rotate_left_124() {
    hdr.st.s32_7 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_op_xor_370() {
    hdr.st.s32_5 = hdr.sc.s32_8 ^ hdr.sc.s32_10;
    hdr.st.s32_4 = hdr.sc.s32_9 ^ hdr.st.s32_3;
  }

  action compute_rotate_left_125() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_5[26:0] ++ hdr.st.s32_5[31:27]; }
    hdr.sc.s32_9 = hdr.st.s32_4[23:0] ++ hdr.st.s32_4[31:24];
  }

  action compute_rotate_left_127_x() {
    hdr.sc.s32_10 = (hdr.st.s32_3) + (hdr.st.s32_5);
  }

  action compute_op_add_373() {
    hdr.sc.s32_11 = hdr.st.s32_7 + hdr.st.s32_4;
  }

  action compute_rotate_left_127() {
    hdr.sc.s32_0 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_rotate_left_128_x() {
    hdr.st.s32_7 = (hdr.sc.s32_8) ^ (hdr.sc.s32_10);
  }

  action compute_rotate_left_129_x() {
    hdr.st.s32_5 = (hdr.sc.s32_9) ^ (hdr.sc.s32_11);
  }

  action compute_rotate_left_128() {
    @in_hash { hdr.sc.s32_8 = hdr.st.s32_7[18:0] ++ hdr.st.s32_7[31:19]; }
  }

  action compute_rotate_left_130_x() {
    hdr.sc.s32_10 = (hdr.sc.s32_11) + (hdr.st.s32_7);
  }

  action compute_rotate_left_129() {
    @in_hash { hdr.sc.s32_9 = hdr.st.s32_5[24:0] ++ hdr.st.s32_5[31:25]; }
  }

  action compute_rotate_left_130() {
    hdr.st.s32_7 = hdr.sc.s32_10[15:0] ++ hdr.sc.s32_10[31:16];
  }

  action compute_op_add_377() {
    hdr.st.s32_3 = hdr.sc.s32_0 + hdr.st.s32_5;
  }

  action compute_op_xor_378() {
    hdr.st.s32_4 = hdr.sc.s32_9 ^ hdr.st.s32_3;
    hdr.st.s32_5 = hdr.sc.s32_8 ^ hdr.sc.s32_10;
  }

  action compute_op_xor_399() {
    hdr.st.s32_3 = hdr.st.s32_3 ^ hdr.st.s32_6;
  }

  action compute_op_xor_402() {
    @in_hash { hdr.st.s32_4 = hdr.st.s32_4 ^ hdr.hdr2.data1; }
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
    @in_hash { hdr.st.s32_6 = hdr.st.s32_5; }
  }

  action compute_op_xor_456() {
    @in_hash { eg_md.op_xor_456_out = hdr.st.s32_3 ^ hdr.st.s32_5 ^ hdr.st.s32_7 ^ hdr.st.s32_4; }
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

  apply {
    hdr.sc.setValid();
    if (hdr.egress_state.code_path == 0 || hdr.egress_state.code_path == 1 || hdr.egress_state.code_path == 2 || hdr.egress_state.code_path == 3 || hdr.egress_state.code_path == 4 || hdr.egress_state.code_path == 5) {
      if (hdr.egress_state.code_path == 1) {
        // EP node  241114:ArithmeticOp
        // BDD node 286:op_xor
        compute_op_xor_289();
      }
      if (hdr.egress_state.code_path == 0 || hdr.egress_state.code_path == 3) {
        compute_op_xor_361();
      }
      if (hdr.egress_state.code_path == 0 || hdr.egress_state.code_path == 3) {
        compute_op_xor_364();
      }
      if (hdr.egress_state.code_path == 1 || hdr.egress_state.code_path == 4) {
        compute_op_xor_399();
      }
      if (hdr.egress_state.code_path == 2) {
        // EP node  500585:RotateLeft
        // BDD node 76:rotate_left
        compute_op_sub_333();
      }
      compute_rotate_left_121_x();
      if (hdr.egress_state.code_path == 4) {
        compute_op_xor_402();
      }
      if (hdr.egress_state.code_path == 2) {
        compute_op_lshr_334();
      }
      compute_op_add_365();
      compute_rotate_left_121();
      compute_rotate_left_119();
      compute_rotate_left_122_x();
      compute_rotate_left_123_x();
      compute_op_add_369();
      compute_rotate_left_122();
      compute_rotate_left_123();
      compute_rotate_left_124_x();
      compute_op_xor_370();
      compute_rotate_left_124();
      compute_op_add_373();
      compute_rotate_left_125();
      compute_rotate_left_127_x();
      compute_rotate_left_127();
      compute_rotate_left_128_x();
      compute_rotate_left_129_x();
      compute_rotate_left_128();
      compute_rotate_left_130_x();
      if (hdr.egress_state.code_path == 5) {
        // EP node  497559:RotateLeft
        // BDD node 168:rotate_left
        // EP node  502860:RotateLeft
        // BDD node 169:rotate_left
        // EP node  507048:ArithmeticOp
        // BDD node 434:op_add
        // EP node  511259:RotateLeft
        // BDD node 170:rotate_left
        // EP node  515106:ArithmeticOp
        // BDD node 436:op_add
        // EP node  519747:RotateLeft
        // BDD node 171:rotate_left
        // EP node  523634:ArithmeticOp
        // BDD node 437:op_xor
        // EP node  528323:RotateLeft
        // BDD node 172:rotate_left
        // EP node  531859:ArithmeticOp
        // BDD node 438:op_add
        // EP node  536202:ArithmeticOp
        // BDD node 439:op_xor
        // EP node  540171:ArithmeticOp
        // BDD node 440:op_add
        // EP node  544957:ArithmeticOp
        // BDD node 441:op_xor
        // EP node  550168:ArithmeticOp
        // BDD node 443:op_xor
        // EP node  555807:RotateLeft
        // BDD node 173:rotate_left
        // EP node  561876:RotateLeft
        // BDD node 174:rotate_left
        // EP node  567569:RotateLeft
        // BDD node 175:rotate_left
        // EP node  572065:ArithmeticOp
        // BDD node 442:op_add
        // EP node  576584:RotateLeft
        // BDD node 176:rotate_left
        // EP node  580711:ArithmeticOp
        // BDD node 444:op_add
        // EP node  585688:RotateLeft
        // BDD node 177:rotate_left
        // EP node  589855:ArithmeticOp
        // BDD node 445:op_xor
        // EP node  594880:RotateLeft
        // BDD node 178:rotate_left
        // EP node  599089:ChecksumUpdate
        // BDD node 179:nf_set_rte_ipv4_udptcp_checksum
        // EP node  603317:ArithmeticOp
        // BDD node 446:op_lshr
        compute_op_lshr_446();
        compute_op_sub_447();
        compute_op_lshr_448();
      }
      if (hdr.egress_state.code_path == 2 || hdr.egress_state.code_path == 5) {
        compute_op_add_450_b();
      }
      compute_rotate_left_129();
      compute_rotate_left_130();
      compute_op_add_377();
      compute_op_xor_378();
      if (hdr.egress_state.code_path == 2) {
      }
      if (hdr.egress_state.code_path == 2 || hdr.egress_state.code_path == 5) {
        compute_op_xor_456();
      }
      if (hdr.egress_state.code_path == 5) {
        // EP node  607141:ArithmeticOp
        // BDD node 447:op_sub
        // EP node  610983:ArithmeticOp
        // BDD node 448:op_lshr
        // EP node  613986:ArithmeticOp
        // BDD node 449:op_xor
        // EP node  616573:ArithmeticOp
        // BDD node 450:op_add
        // EP node  619172:ArithmeticOp
        // BDD node 451:op_add
        // EP node  621783:ArithmeticOp
        // BDD node 452:op_xor
        // EP node  624406:ArithmeticOp
        // BDD node 453:op_xor
        // EP node  627041:ArithmeticOp
        // BDD node 454:op_xor
        // EP node  629247:ArithmeticOp
        // BDD node 455:op_xor
        // EP node  631021:ArithmeticOp
        // BDD node 456:op_xor
        // EP node  632803:ModifyHeader
        // BDD node 180:packet_return_chunk
        hdr_val2_calc();
        hdr_val3_calc();
        hdr_val4_calc();
        rewrite_180();
        // EP node  634593:ModifyHeader
        // BDD node 181:packet_return_chunk
        rewrite_181();
        // EP node  637300:Forward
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
        // EP node  505522:RotateLeft
        // BDD node 77:rotate_left
        // EP node  509342:RotateLeft
        // BDD node 78:rotate_left
        // EP node  513564:ArithmeticOp
        // BDD node 321:op_add
        // EP node  517424:RotateLeft
        // BDD node 79:rotate_left
        // EP node  522076:ArithmeticOp
        // BDD node 323:op_add
        // EP node  525976:RotateLeft
        // BDD node 80:rotate_left
        // EP node  530285:ArithmeticOp
        // BDD node 324:op_xor
        // EP node  534225:RotateLeft
        // BDD node 81:rotate_left
        // EP node  538184:ArithmeticOp
        // BDD node 325:op_add
        // EP node  542561:ArithmeticOp
        // BDD node 326:op_xor
        // EP node  547359:ArithmeticOp
        // BDD node 327:op_add
        // EP node  552984:ArithmeticOp
        // BDD node 328:op_xor
        // EP node  559444:ArithmeticOp
        // BDD node 330:op_xor
        // EP node  565126:RotateLeft
        // BDD node 82:rotate_left
        // EP node  570427:RotateLeft
        // BDD node 83:rotate_left
        // EP node  574527:RotateLeft
        // BDD node 84:rotate_left
        // EP node  579057:ArithmeticOp
        // BDD node 329:op_add
        // EP node  583197:RotateLeft
        // BDD node 85:rotate_left
        // EP node  588185:ArithmeticOp
        // BDD node 331:op_add
        // EP node  592365:RotateLeft
        // BDD node 86:rotate_left
        // EP node  596982:ArithmeticOp
        // BDD node 332:op_xor
        // EP node  601623:RotateLeft
        // BDD node 87:rotate_left
        // EP node  605439:ArithmeticOp
        // BDD node 333:op_sub
        // EP node  609273:ArithmeticOp
        // BDD node 334:op_lshr
        // EP node  612697:ArithmeticOp
        // BDD node 335:op_add
        // EP node  615278:ArithmeticOp
        // BDD node 336:op_xor
        // EP node  617871:ArithmeticOp
        // BDD node 337:op_add
        // EP node  620476:ArithmeticOp
        // BDD node 338:op_add
        // EP node  623093:ArithmeticOp
        // BDD node 339:op_xor
        // EP node  625722:ArithmeticOp
        // BDD node 340:op_xor
        // EP node  628363:ArithmeticOp
        // BDD node 341:op_xor
        // EP node  630133:ArithmeticOp
        // BDD node 342:op_xor
        // EP node  631911:ArithmeticOp
        // BDD node 343:op_xor
        // EP node  633697:ArithmeticOp
        // BDD node 344:op_xor
        // EP node  635491:If
        // BDD node 90:if
        bool cond0 = false;
        if ((eg_md.cond_operand_90_0_out[31:8]) == (24w0x000000)){
          if ((eg_md.cond_operand_90_0_out[7:0]) <= (8w0x02)){
            cond0 = true;
          }
        }
        if (cond0) {
          // EP node  635492:Then
          // BDD node 90:if
          // EP node  641829:ChecksumUpdate
          // BDD node 91:nf_set_rte_ipv4_udptcp_checksum
          // EP node  642739:ModifyHeader
          // BDD node 92:packet_return_chunk
          hdr_val0_calc();
          hdr_val1_calc();
          rewrite_92();
          // EP node  643651:ModifyHeader
          // BDD node 93:packet_return_chunk
          rewrite_93();
          // EP node  645478:Forward
          // BDD node 95:FORWARD
          eg_md.redo_checksum = 1;
          eg_md.l4_len = 16w20;
          hdr.recirc.setInvalid();
          hdr.egress_state.setInvalid();
          hdr.st.setInvalid();
        } else {
          // EP node  635493:Else
          // BDD node 90:if
          // EP node  640921:Drop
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

