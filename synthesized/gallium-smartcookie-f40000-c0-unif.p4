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
  bit<32> bf_1249835474944_estimate;
  bit<32> dev;
  bit<32> vector_reg_value0;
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
  bit<32> s32_1;
  bit<32> s32_2;
  bit<32> s32_4;
  bit<32> s32_6;
  bit<32> s32_8;
}

// The chain's temporaries: header fields for the same reason, but nothing crosses a cut in
// them, so the header is valid inside a pass only and invalidated before every deparser: it
// never travels with the packet, whose bytes on the recirculation ports are the throughput.
header scratch_h {
  bit<32> s32_3;
  bit<32> s32_5;
  bit<32> s32_7;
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
  bit<32> data2;
  bit<32> data3;
  bit<32> data4;
}
header hdr2_h {
  bit<32> data0;
  bit<32> data1;
  bit<32> data2;
  bit<16> data3;
  bit<16> data4;
  bit<32> data5;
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
  scratch_h sc;
  state_h st;

  hdr0_h hdr0;
  hdr1_h hdr1;
  hdr2_h hdr2;
  hdr3_h hdr3;
  hdr4_h hdr4;

}

struct synapse_ingress_metadata_t {
  bit<8> vector_register_1247687987200_0_op;
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<32> bf_1249835474944_estimate;
  bit<8> bf_1249835474944_row_hits;
  bit<32> vector_reg_value0;
  bit<32> vector_reg_value1;
  bit<32> op_lshr_457_out;
  bit<16> pkt_len;
  bit<1> pc_3;
  bit<1> pc_5;
  bit<1> pc_201;
  bit<1> pc_204;
  bit<1> pc_205;
  bit<1> pc_6;
  bit<1> pc_10;

}

struct synapse_egress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  scratch_h sc;
  state_h st;


}

struct synapse_egress_metadata_t {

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
    transition select (hdr.hdr1.data2[23:0][23:16]) {
      8w0x11: parser_201;
      default: parser_6;
    }
  }
  state parser_6 {
    meta.pc_5 = 1;
    transition parser_6_0;
  }
  state parser_6_0 {
    transition select (hdr.hdr1.data2[23:0][23:16]) {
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
  
  action set_egress_port(bit<16> port) {
    ig_tm_md.ucast_egress_port = port[8:0];
  }

  action fwd(bit<16> port) {
    hdr.cpu.setInvalid();

    set_egress_port(port);
  }

  action fwd_to_cpu() {
    hdr.cuckoo.setInvalid();
    meta.leaving = 2;
    hdr.recirc.setInvalid();

    set_egress_port(CPU_PCIE_PORT);
  }

  action fwd_nf_dev(bit<16> port) {
    hdr.cpu.setInvalid();
    hdr.cuckoo.setInvalid();
    meta.leaving = 1;
    hdr.recirc.setInvalid();
    hdr.st.setInvalid();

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
      hdr.hdr1.data3,
      hdr.hdr1.data4,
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
      hdr.hdr1.data3,
      hdr.hdr1.data4,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1249835474944_row_hits[1:1] = bf_1249835474944_row_1_read_value[0:0];
  }

  Register<bit<32>,_>(1, 0) vector_register_1247687987200_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_read_2095 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action compute_rotate_left_107() {
    hdr.st.s32_0 = 32w2225785509;
    hdr.st.s32_1 = (32w0x3b355c4b) ^ (hdr.hdr1.data3);
  }

  action compute_rotate_left_107_k() {
    hdr.st.s32_2 = 32w2862247782;
  }

  action compute_rotate_left_108() {
    hdr.sc.s32_3 = hdr.st.s32_1[23:0] ++ hdr.st.s32_1[31:24];
    hdr.st.s32_0 = (32w0x6f66aa9a) ^ (hdr.st.s32_0);
    hdr.st.s32_4 = 32w0x5d574351 + hdr.st.s32_1;
  }

  action compute_rotate_left_110() {
    @in_hash { hdr.sc.s32_5 = hdr.st.s32_0[18:0] ++ hdr.st.s32_0[31:19]; }
    hdr.sc.s32_3 = (hdr.sc.s32_3) ^ (hdr.st.s32_4);
    hdr.st.s32_1 = hdr.st.s32_1 + hdr.st.s32_0;
  }

  action compute_rotate_left_111() {
    @in_hash { hdr.st.s32_0 = hdr.sc.s32_3[24:0] ++ hdr.sc.s32_3[31:25]; }
    hdr.st.s32_2 = hdr.st.s32_2 + hdr.sc.s32_3;
  }

  action compute_rotate_left_111_k() {
    hdr.st.s32_1 = (32w0x5d574351) + (hdr.st.s32_1);
  }

  action compute_rotate_left_112() {
    hdr.st.s32_6 = hdr.st.s32_1[15:0] ++ hdr.st.s32_1[31:16];
    hdr.st.s32_4 = hdr.sc.s32_5 ^ hdr.st.s32_1;
    hdr.sc.s32_3 = hdr.st.s32_0 ^ hdr.st.s32_2;
  }

  action compute_rotate_left_113() {
    @in_hash { hdr.sc.s32_7 = hdr.st.s32_4[26:0] ++ hdr.st.s32_4[31:27]; }
    hdr.st.s32_8 = hdr.sc.s32_3[23:0] ++ hdr.sc.s32_3[31:24];
    hdr.st.s32_2 = (hdr.st.s32_2) + (hdr.st.s32_4);
    hdr.st.s32_6 = hdr.st.s32_6 + hdr.sc.s32_3;
  }

  action compute_rotate_left_115() {
    hdr.st.s32_4 = hdr.st.s32_2[15:0] ++ hdr.st.s32_2[31:16];
    hdr.sc.s32_3 = (hdr.sc.s32_7) ^ (hdr.st.s32_2);
    hdr.st.s32_0 = (hdr.st.s32_8) ^ (hdr.st.s32_6);
  }

  action compute_rotate_left_116() {
    @in_hash { hdr.st.s32_1 = hdr.sc.s32_3[18:0] ++ hdr.sc.s32_3[31:19]; }
  }

  action compute_rotate_left_117() {
    @in_hash { hdr.st.s32_8 = hdr.st.s32_0[24:0] ++ hdr.st.s32_0[31:25]; }
    hdr.st.s32_6 = (hdr.st.s32_6) + (hdr.sc.s32_3);
    hdr.st.s32_4 = hdr.st.s32_4 + hdr.st.s32_0;
  }

  action compute_rotate_left_118() {
    hdr.st.s32_2 = hdr.st.s32_6[15:0] ++ hdr.st.s32_6[31:16];
    hdr.st.s32_8 = hdr.st.s32_8 ^ hdr.st.s32_4;
    hdr.st.s32_0 = hdr.st.s32_1 ^ hdr.st.s32_6;
  }

  Hash<bit<20>>(HashAlgorithm_t.CRC32) bf_1249835474944_hash_0_68481;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1249835474944_hash_1_68481_poly; // p1
  Hash<bit<20>>(HashAlgorithm_t.CUSTOM, bf_1249835474944_hash_1_68481_poly) bf_1249835474944_hash_1_68481;

  RegisterAction<bit<1>, bit<20>, void>(bf_1249835474944_row_0) bf_1249835474944_row_0_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1249835474944_row_0_set_to_one_execute() {
    bf_1249835474944_row_0_set_to_one.execute(bf_1249835474944_hash_0_68481.get({
      hdr.hdr1.data3,
      hdr.hdr1.data4,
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
    bf_1249835474944_row_1_set_to_one.execute(bf_1249835474944_hash_1_68481.get({
      hdr.hdr1.data3,
      hdr.hdr1.data4,
      hdr.hdr2.data0[31:16],
      hdr.hdr2.data0[15:0]
    }));
  }


  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_read_73763 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action compute_op_lshr_457() {
    meta.op_lshr_457_out = meta.time;
  }


  action regexec_vector_register_1247687987200_0_read_2095_2095() {
    meta.vector_reg_value0 = vector_register_1247687987200_0_read_2095.execute(32w0x00000000);
  }
  action regexec_vector_register_1247687987200_0_read_73763_73763() {
    meta.vector_reg_value0 = vector_register_1247687987200_0_read_73763.execute(32w0x00000000);
  }
  table vector_register_1247687987200_0_tbl {
    key = { meta.vector_register_1247687987200_0_op: exact; }
    actions = { regexec_vector_register_1247687987200_0_read_2095_2095; regexec_vector_register_1247687987200_0_read_73763_73763; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247687987200_0_read_2095_2095();
      2 : regexec_vector_register_1247687987200_0_read_73763_73763();
    }
    default_action = NoAction();
    size = 2;
  }
  apply {
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data0[15:0] + 14;
    }
    hdr.sc.setValid();
    hdr.st.setValid();

    ingress_port_to_nf_dev.apply();
    hdr.cpu.time = meta.time;

    ig_tm_md.bypass_egress = 1;


    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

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
                // EP node  82906:Forward
                // BDD node 9:FORWARD
                @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data4[31:24]); }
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
                      compute_rotate_left_107();
                      compute_rotate_left_107_k();
                      compute_rotate_left_108();
                      compute_rotate_left_110();
                      compute_rotate_left_111();
                      compute_rotate_left_111_k();
                      compute_rotate_left_112();
                      compute_rotate_left_113();
                      compute_rotate_left_115();
                      compute_rotate_left_116();
                      compute_rotate_left_117();
                      compute_rotate_left_118();
                      if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[7:0])) & (32w0x00000002))){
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
                          // EP node  41415:RotateLeft
                          // BDD node 16:rotate_left
                          // EP node  42815:RotateLeft
                          // BDD node 17:rotate_left
                          // EP node  43568:RotateLeft
                          // BDD node 18:rotate_left
                          // EP node  44256:RotateLeft
                          // BDD node 19:rotate_left
                          // EP node  44952:ArithmeticOp
                          // BDD node 231:op_xor
                          // EP node  45581:ArithmeticOp
                          // BDD node 232:op_add
                          // EP node  46296:RotateLeft
                          // BDD node 20:rotate_left
                          // EP node  47019:ArithmeticOp
                          // BDD node 233:op_xor
                          // EP node  47672:ArithmeticOp
                          // BDD node 234:op_add
                          // EP node  48414:RotateLeft
                          // BDD node 21:rotate_left
                          // EP node  49083:ArithmeticOp
                          // BDD node 235:op_add
                          // EP node  49843:ArithmeticOp
                          // BDD node 236:op_xor
                          // EP node  50612:ArithmeticOp
                          // BDD node 237:op_add
                          // EP node  51475:ArithmeticOp
                          // BDD node 238:op_xor
                          // EP node  52434:ArithmeticOp
                          // BDD node 240:op_xor
                          // EP node  53404:RotateLeft
                          // BDD node 22:rotate_left
                          // EP node  54384:RotateLeft
                          // BDD node 23:rotate_left
                          // EP node  55198:RotateLeft
                          // BDD node 24:rotate_left
                          // EP node  55931:ArithmeticOp
                          // BDD node 239:op_add
                          // EP node  56763:RotateLeft
                          // BDD node 25:rotate_left
                          // EP node  57603:ArithmeticOp
                          // BDD node 241:op_add
                          // EP node  58453:RotateLeft
                          // BDD node 26:rotate_left
                          // EP node  59311:ArithmeticOp
                          // BDD node 242:op_xor
                          // EP node  60179:RotateLeft
                          // BDD node 27:rotate_left
                          // EP node  60960:ArithmeticOp
                          // BDD node 243:op_add
                          // EP node  61846:ArithmeticOp
                          // BDD node 244:op_xor
                          // EP node  62741:ArithmeticOp
                          // BDD node 245:op_add
                          // EP node  63744:ArithmeticOp
                          // BDD node 246:op_xor
                          // EP node  64857:ArithmeticOp
                          // BDD node 248:op_xor
                          // EP node  65891:SendToController
                          // BDD node 247:op_xor
                          fwd_op = fwd_op_t.FORWARD_TO_CPU;
                          build_cpu_hdr(1);
                          hdr.cpu.bf_1249835474944_estimate = meta.bf_1249835474944_estimate;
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
                        if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[7:0])) & (32w0x00000010))){
                          // EP node  1826:Then
                          // BDD node 104:if
                          // EP node  2095:VectorRegisterLookup
                          // BDD node 105:vector_borrow
                          meta.vector_register_1247687987200_0_op = 1;
                          // EP node  3129:Ignore
                          // BDD node 106:vector_return
                          // EP node  3452:RotateLeft
                          // BDD node 107:rotate_left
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
                          // EP node  18875:SendToController
                          // BDD node 361:op_xor
                          fwd_op = fwd_op_t.FORWARD_TO_CPU;
                          build_cpu_hdr(0);
                          hdr.cpu.dev = meta.dev;
                          vector_register_1247687987200_0_tbl.apply();
                          hdr.cpu.vector_reg_value0 = meta.vector_reg_value0;
                        } else {
                          // EP node  1827:Else
                          // BDD node 104:if
                          // EP node  86951:Drop
                          // BDD node 187:DROP
                          fwd_op = fwd_op_t.DROP;
                        }
                      }
                    } else {
                      // EP node  278:Else
                      // BDD node 12:if
                      // EP node  66119:If
                      // BDD node 188:if
                      if ((32w0x00000000) == (((bit<32>)(hdr.hdr2.data3[7:0])) & (32w0x00000040))){
                        // EP node  66120:Then
                        // BDD node 188:if
                        // EP node  67543:Forward
                        // BDD node 192:FORWARD
                        @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data4[31:24]); }
                      } else {
                        // EP node  66121:Else
                        // BDD node 188:if
                        // EP node  68481:BloomFilterSet
                        // BDD node 193:bf_set
                        bf_1249835474944_row_0_set_to_one_execute();
                        bf_1249835474944_row_1_set_to_one_execute();
                        // EP node  70050:Drop
                        // BDD node 197:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    }
                  }
                } else {
                  // EP node  124:Else
                  // BDD node 10:if
                  // EP node  84044:ParserReject
                  // BDD node 200:DROP
                }
              }
            } else {
              // EP node  40:Else
              // BDD node 5:if
              // EP node  70409:ParserCondition
              // BDD node 201:if
              if (meta.pc_201 == 1) {
                // EP node  70410:Then
                // BDD node 201:if
                // EP node  70779:ParserExtraction
                // BDD node 202:packet_borrow_next_chunk
                if(hdr.hdr3.isValid()) {
                  // EP node  71397:If
                  // BDD node 203:if
                  if ((16w0x0000) == (meta.dev[15:0])){
                    // EP node  71398:Then
                    // BDD node 203:if
                    // EP node  71906:ParserCondition
                    // BDD node 204:if
                    if (meta.pc_204 == 1) {
                      // EP node  71907:Then
                      // BDD node 204:if
                      // EP node  72427:ParserCondition
                      // BDD node 205:if
                      if (meta.pc_205 == 1) {
                        // EP node  72428:Then
                        // BDD node 205:if
                        // EP node  88565:Forward
                        // BDD node 209:FORWARD
                        @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data4[31:24]); }
                      } else {
                        // EP node  72429:Else
                        // BDD node 205:if
                        // EP node  72960:ParserExtraction
                        // BDD node 210:packet_borrow_next_chunk
                        if(hdr.hdr4.isValid()) {
                          // EP node  73763:VectorRegisterLookup
                          // BDD node 211:vector_borrow
                          meta.vector_register_1247687987200_0_op = 2;
                          // EP node  74171:ArithmeticOp
                          // BDD node 457:op_lshr
                          compute_op_lshr_457();
                          // EP node  75936:SendToController
                          // BDD node 212:vector_return
                          fwd_op = fwd_op_t.FORWARD_TO_CPU;
                          build_cpu_hdr(2);
                          hdr.cpu.op_lshr_457_out = (bit<64>)meta.op_lshr_457_out;
                          vector_register_1247687987200_0_tbl.apply();
                        }
                      }
                    } else {
                      // EP node  71908:Else
                      // BDD node 204:if
                      // EP node  87975:Forward
                      // BDD node 221:FORWARD
                      @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data4[31:24]); }
                    }
                  } else {
                    // EP node  71399:Else
                    // BDD node 203:if
                    // EP node  87243:Forward
                    // BDD node 225:FORWARD
                    @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data4[31:24]); }
                  }
                }
              } else {
                // EP node  70411:Else
                // BDD node 201:if
                // EP node  84774:Forward
                // BDD node 228:FORWARD
                @in_hash { nf_dev[15:0] = (bit<16>)(hdr.hdr1.data4[31:24]); }
              }
            }
          }
        } else {
          // EP node  7:Else
          // BDD node 3:if
          // EP node  79621:ParserReject
          // BDD node 230:DROP
        }
      }
    }

    forwarding_tbl.apply();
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


  apply {

  }
}

control EgressDeparser(
  packet_out pkt,
  inout synapse_egress_headers_t hdr,
  in    synapse_egress_metadata_t eg_md,
  in    egress_intrinsic_metadata_for_deparser_t ig_intr_dprs_md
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
