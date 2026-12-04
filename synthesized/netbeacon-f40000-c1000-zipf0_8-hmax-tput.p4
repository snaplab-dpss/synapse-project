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
  bit<16> time_low; // The 16 bits of the clock below those.
  @padding bit<16> align_2;
  bit<32> vector_reg_value0;
  bit<8> vector_reg_value10;
  @padding bit<24> align_4;
  bit<64> op_lshr_246_out;
  bit<32> vector_reg_value12;
  bit<32> decision_trees_1240708677632_value;
  bit<32> decision_trees_1240440242176_value;
  bit<32> hll_hash0;
  bit<32> dev;

}

header recirc_h {
  bit<16> code_path;
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> f32_0;
  bit<32> f32_1;
  bit<8> f8_0;
  bit<32> f32_2;


};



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
  bit<16> data0;
  bit<16> data1;
  bit<32> data2;
  bit<32> data3;
  bit<32> data4;
  bit<32> data5;
}
header hdr2_h {
  bit<32> data0;
}
header hdr3_h {
  bit<32> data0;
}
header hdr4_h {
  bit<32> data0;
  bit<32> data1;
  bit<32> data2;
  bit<32> data3;
}
header cache_table_1239902846976_digest_hdr {
  bit<32> data0;
  bit<32> data1;
  bit<16> data2;
  bit<16> data3;
  bit<8> data4;
  bit<32> data5;
}



struct synapse_ingress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  cuckoo_h cuckoo;

  hdr0_h hdr0;
  hdr1_h hdr1;
  hdr2_h hdr2;
  hdr3_h hdr3;
  hdr4_h hdr4;

}

struct synapse_ingress_metadata_t {
  bit<8> vector_register_1251446091776_0_op;
  bit<16> register_index_0;
  bit<8> vector_register_1250372345856_0_op;
  bit<8> vector_register_1249298608128_0_op;
  bit<8> vector_register_1247956430848_0_op;
  bit<8> vector_register_1252788273152_0_op;
  bit<8> vector_register_1252251402240_0_op;
  bit<8> vector_register_1248493297664_0_op;
  bit<8> vector_register_1247419555840_0_op;
  bit<8> vector_register_1246882680832_0_op;
  bit<8> vector_register_1247151116288_0_op;
  bit<8> vector_register_1246077374464_0_op;
  bit<8> vector_register_1253593575424_0_op;
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<16> time_low; // ingress_mac_tstamp[15:0], the clock below what `time` keeps
  bit<32> key_32b_0;
  bit<32> key_32b_1;
  bit<16> key_16b_2;
  bit<16> key_16b_3;
  bit<8> key_8b_4;
  bool hit0;
  bit<16> hash_41_in0;
  bit<16> hash_41_in1;
  bit<32> vector_reg_value0;
  bit<8> vector_reg_value1;
  bit<32> vector_register_1253593575424_0_operand;
  bit<8> vector_reg_value2;
  bit<32> vector_reg_value3;
  bit<32> op_lshr_246_out;
  bit<16> vector_reg_value4;
  bit<32> regexec_vector_register_1251446091776_0_write_1_33768_index0;
  bit<32> vector_register_1250372345856_0_operand;
  bit<16> vector_register_1249298608128_0_operand;
  bit<16> vector_reg_value5;
  bit<16> vector_register_1247956430848_0_operand;
  bit<16> vector_reg_value6;
  bit<16> vector_register_1252788273152_0_operand;
  bit<16> vector_reg_value7;
  bit<8> vector_register_1252251402240_0_operand;
  bit<8> vector_reg_value8;
  bit<32> approximate_square_912334e5_0_key;
  bit<32> approximate_square_912334e5_0_out;
  bit<32> vector_register_1248493297664_0_operand;
  bit<8> vector_register_1246077374464_0_operand;
  bit<32> vector_reg_value9;
  bit<8> vector_reg_value10;
  bit<8> vector_reg_value11;
  bit<32> vector_reg_value12;
  bit<16> vector_reg_value13;
  bit<32> vector_reg_value14;
  bit<8> vector_reg_value15;
  bit<8> vector_register_1246882680832_0_operand;
  bit<8> vector_reg_value16;
  bit<32> cache_table_1239902846976_digest_key_32b_0;
  bit<32> cache_table_1239902846976_digest_key_32b_1;
  bit<16> cache_table_1239902846976_digest_key_16b_2;
  bit<16> cache_table_1239902846976_digest_key_16b_3;
  bit<8> cache_table_1239902846976_digest_key_8b_4;
  bit<32> cache_table_1239902846976_digest_value;
  bit<16> vector_register_1251446091776_0_operand;
  bit<16> vector_reg_value17;
  bit<16> reg_sum0;
  bit<32> vector_reg_value18;
  bit<16> vector_reg_value19;
  bit<32> reg_result0;
  bit<16> vector_reg_value20;
  bit<32> reg_result1;
  bit<32> op_lshr_248_a_out;
  bit<32> op_lshr_248_out;
  bit<16> vector_reg_value21;
  bit<16> reg_sum1;
  bit<8> vector_reg_value22;
  bit<8> reg_sum2;
  bit<32> vector_reg_value23;
  bit<32> vector_register_1247419555840_0_operand;
  bit<32> vector_reg_value24;
  bit<32> op_add_250_out;
  bit<32> approximate_square_912334e5_1_key;
  bit<32> approximate_square_912334e5_1_out;
  bit<32> op_add_251_out;
  bit<32> op_shl_252_out;
  bit<32> regexec_vector_register_1246077374464_0_write_43919_index0;
  bit<32> op_shl_255_out;
  bit<32> regexec_vector_register_1246077374464_0_write_44193_index0;
  bit<32> op_shl_258_out;
  bit<32> regexec_vector_register_1246077374464_0_write_44473_index0;
  bit<32> op_lshr_261_out;
  bit<32> regexec_vector_register_1246077374464_0_write_77051_index0;
  bit<32> op_lshr_264_out;
  bit<32> regexec_vector_register_1246077374464_0_write_82625_index0;
  bit<32> op_lshr_267_out;
  bit<32> regexec_vector_register_1246077374464_0_write_88527_index0;
  bit<32> op_lshr_270_out;
  bit<32> regexec_vector_register_1246077374464_0_write_99974_index0;
  bit<16> pkt_len;
  bit<1> pc_32;
  bit<1> pc_34;
  bit<1> pc_44;
  bit<1> pc_92;
  bit<1> pc_45;
  bit<8> decision_tree_number;
  bit<32> decision_tree_code_0;
  bit<96> decision_tree_code_1;
  bit<72> decision_tree_code_2;
  bit<80> decision_tree_code_3;
  bit<16> decision_tree_feature_4;
  bit<48> decision_tree_code_4;
  bit<32> decision_tree_feature_5;
  bit<72> decision_tree_code_5;
  bit<32> decision_tree_feature_6;
  bit<80> decision_tree_code_6;
  bit<32> decision_tree_feature_2;

}

struct synapse_egress_headers_t {
  cpu_h cpu;
  recirc_h recirc;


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
    meta.pc_32 = 0;
    meta.pc_34 = 0;
    meta.pc_44 = 0;
    meta.pc_92 = 0;
    meta.pc_45 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_32;
  }
  state parser_32 {
    transition parser_32_0;
  }
  state parser_32_0 {
    transition select (hdr.hdr0.data3) {
      16w0x0800: parser_33;
      default: parser_245;
    }
  }
  state parser_33 {
    meta.pc_32 = 1;
    pkt.extract(hdr.hdr1);
    transition parser_34;
  }
  state parser_245 {
    transition reject;
  }
  state parser_34 {
    transition parser_34_0;
  }
  state parser_34_0 {
    transition select (hdr.hdr1.data3[23:16]) {
      8w0x06: parser_38;
      8w0x11: parser_38;
      default: parser_37;
    }
  }
  state parser_37 {
    meta.pc_34 = 1;
    transition reject;
  }
  state parser_38 {
    pkt.extract(hdr.hdr2);
    transition parser_44;
  }
  state parser_44 {
    transition parser_44_0;
  }
  state parser_44_0 {
    transition select (hdr.hdr1.data3[23:16]) {
      8w0x11: parser_45;
      default: parser_92;
    }
  }
  state parser_45 {
    meta.pc_44 = 1;
    transition parser_46;
  }
  state parser_92 {
    transition parser_93;
  }
  state parser_46 {
    meta.pc_45 = 1;
    pkt.extract(hdr.hdr3);
    transition parser_59;
  }
  state parser_93 {
    meta.pc_92 = 1;
    pkt.extract(hdr.hdr4);
    transition parser_106;
  }
  state parser_59 {
    transition accept;
  }
  state parser_106 {
    transition accept;
  }

}


@pa_no_overlay("ingress", "cache_table_1239902846976_table_39_get_value_param0_0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1251446091776_0_write_1_33768_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_43919_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_44193_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_44473_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_77051_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_82625_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_88527_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1246077374464_0_write_99974_index0")
@pa_solitary("ingress", "meta.pc_32")
@pa_solitary("ingress", "meta.pc_34")
@pa_solitary("ingress", "meta.pc_44")
@pa_solitary("ingress", "meta.pc_92")
@pa_solitary("ingress", "meta.pc_45")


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

  bit<1> diff_sign_bit;
  action calculate_diff_32b(bit<32> a, bit<32> b) { diff_sign_bit = (a - b)[31:31]; }
  action calculate_diff_16b(bit<16> a, bit<16> b) { diff_sign_bit = (a - b)[15:15]; }
  action calculate_diff_8b(bit<8> a, bit<8> b) { diff_sign_bit = (a - b)[7:7]; }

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

  bit<32> cache_table_1239902846976_table_39_get_value_param0 = 32w0;
  action cache_table_1239902846976_table_39_get_value(bit<32> _cache_table_1239902846976_table_39_get_value_param0) {
    cache_table_1239902846976_table_39_get_value_param0 = _cache_table_1239902846976_table_39_get_value_param0;
  }

  table cache_table_1239902846976_table_39 {
    key = {
      meta.key_32b_0: exact;
      meta.key_32b_1: exact;
      meta.key_16b_2: exact;
      meta.key_16b_3: exact;
      meta.key_8b_4: exact;
    }
    actions = {
      cache_table_1239902846976_table_39_get_value;
    }
    size = 3334;
  }

  @symmetric("hdr.hdr1.data4", "hdr.hdr1.data5")
  @symmetric("meta.hash_41_in0", "meta.hash_41_in1")
  Hash<bit<32>>(HashAlgorithm_t.CRC32) hash_41;
  @symmetric("hdr.hdr1.data4", "hdr.hdr1.data5")
  @symmetric("meta.hash_41_in0", "meta.hash_41_in1")
  Hash<bit<16>>(HashAlgorithm_t.CRC32) hash_41_low16;
  bit<32> hash_41_value;
  action hash_41_calc() {
    hash_41_value = hash_41.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
    meta.register_index_0 = hash_41_low16.get({
      hdr.hdr1.data4,
      hdr.hdr1.data5,
      meta.hash_41_in0,
      meta.hash_41_in1,
      hdr.hdr1.data3[23:16]
      });
  }
  Register<bit<32>,_>(65536, 0) vector_register_1247151116288_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247151116288_0) vector_register_1247151116288_0_read_306 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1247151116288_0_read_306() {
    meta.vector_reg_value0 = vector_register_1247151116288_0_read_306.execute((bit<32>)meta.register_index_0);
  }
  bit<32> decision_trees_1240708677632_value = 32w0;
  bit<32> decision_trees_1240440242176_value = 32w0;
  Register<bit<8>,_>(65536, 0) vector_register_1246077374464_0;

  RegisterAction<bit<8>, bit<32>, bit<8>>(vector_register_1246077374464_0) vector_register_1246077374464_0_read = {
    void apply(inout bit<8> value, out bit<8> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1246077374464_0_read_2426() {
    meta.vector_reg_value1 = vector_register_1246077374464_0_read.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1253593575424_0;

  RegisterAction2<bit<32>, bit<32>, bit<8>, bit<32>>(vector_register_1253593575424_0) vector_register_1253593575424_0_age_below_250000 = {
    void apply(inout bit<32> value, out bit<8> out_value, out bit<32> cell) {
      cell = value;
      if (meta.vector_register_1253593575424_0_operand - value < 32w250000) {
        out_value = 1;
      } else {
        out_value = 0;
      }
    }
  };

  action regexec_vector_register_1253593575424_0_age_below_250000_2616() {
    meta.vector_reg_value2 = vector_register_1253593575424_0_age_below_250000.execute((bit<32>)hash_41_value[15:0], meta.vector_reg_value3);
  }
  action compute_op_lshr_246() {
    meta.op_lshr_246_out = (meta.time[25:0] ++ meta.time_low[15:10]);
  }

  action rewrite_57() {
  }
  Register<bit<16>,_>(65536, 0) vector_register_1251446091776_0;

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1251446091776_0) vector_register_1251446091776_0_read = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1251446091776_0_read_28275() {
    meta.vector_reg_value4 = vector_register_1251446091776_0_read.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<16>, bit<32>, void>(vector_register_1251446091776_0) vector_register_1251446091776_0_write_1 = {
    void apply(inout bit<16> value) {
      value = 16w1;
    }
  };

  action regexec_vector_register_1251446091776_0_write_1_33768() {
    vector_register_1251446091776_0_write_1.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1250372345856_0;

  RegisterAction<bit<32>, bit<32>, void>(vector_register_1250372345856_0) vector_register_1250372345856_0_write = {
    void apply(inout bit<32> value) {
      value = meta.vector_register_1250372345856_0_operand;
    }
  };

  action regexec_vector_register_1250372345856_0_write_39322() {
    vector_register_1250372345856_0_write.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<16>,_>(65536, 0) vector_register_1249298608128_0;

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1249298608128_0) vector_register_1249298608128_0_update = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
      value = meta.vector_register_1249298608128_0_operand;
    }
  };


  action regexec_vector_register_1249298608128_0_update_43650() {
    meta.vector_reg_value5 = vector_register_1249298608128_0_update.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<16>,_>(65536, 0) vector_register_1247956430848_0;

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1247956430848_0) vector_register_1247956430848_0_update = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
      value = meta.vector_register_1247956430848_0_operand;
    }
  };


  action regexec_vector_register_1247956430848_0_update_49006() {
    meta.vector_reg_value6 = vector_register_1247956430848_0_update.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<16>,_>(65536, 0) vector_register_1252788273152_0;

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1252788273152_0) vector_register_1252788273152_0_update = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
      value = meta.vector_register_1252788273152_0_operand;
    }
  };


  action regexec_vector_register_1252788273152_0_update_54692() {
    meta.vector_reg_value7 = vector_register_1252788273152_0_update.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<8>,_>(65536, 0) vector_register_1252251402240_0;

  RegisterAction<bit<8>, bit<32>, bit<8>>(vector_register_1252251402240_0) vector_register_1252251402240_0_update = {
    void apply(inout bit<8> value, out bit<8> out_value) {
      out_value = value;
      value = meta.vector_register_1252251402240_0_operand;
    }
  };


  action regexec_vector_register_1252251402240_0_update_59460() {
    meta.vector_reg_value8 = vector_register_1252251402240_0_update.execute((bit<32>)meta.register_index_0);
  }
  action approximate_square_912334e5_0_get_value(bit<32> v) {
    meta.approximate_square_912334e5_0_out = v;
  }
  table approximate_square_912334e5_0 {
    key = { meta.approximate_square_912334e5_0_key: ternary; }
    actions = { approximate_square_912334e5_0_get_value; }
    size = 267;
    default_action = approximate_square_912334e5_0_get_value(0);
    const entries = {
      32w1 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(1);
      32w2 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(4);
      32w3 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(9);
      32w4 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(16);
      32w5 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(25);
      32w6 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(36);
      32w7 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(49);
      32w8 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(64);
      32w9 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(81);
      32w10 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(100);
      32w11 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(121);
      32w12 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(144);
      32w13 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(169);
      32w14 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(196);
      32w15 &&& 32w4294967295 : approximate_square_912334e5_0_get_value(225);
      32w16 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(256);
      32w18 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(324);
      32w20 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(400);
      32w22 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(484);
      32w24 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(576);
      32w26 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(676);
      32w28 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(784);
      32w30 &&& 32w4294967294 : approximate_square_912334e5_0_get_value(900);
      32w32 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(1024);
      32w36 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(1296);
      32w40 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(1600);
      32w44 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(1936);
      32w48 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(2304);
      32w52 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(2704);
      32w56 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(3136);
      32w60 &&& 32w4294967292 : approximate_square_912334e5_0_get_value(3600);
      32w64 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(4096);
      32w72 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(5184);
      32w80 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(6400);
      32w88 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(7744);
      32w96 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(9216);
      32w104 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(10816);
      32w112 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(12544);
      32w120 &&& 32w4294967288 : approximate_square_912334e5_0_get_value(14400);
      32w128 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(16384);
      32w144 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(20736);
      32w160 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(25600);
      32w176 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(30976);
      32w192 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(36864);
      32w208 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(43264);
      32w224 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(50176);
      32w240 &&& 32w4294967280 : approximate_square_912334e5_0_get_value(57600);
      32w256 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(65536);
      32w288 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(82944);
      32w320 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(102400);
      32w352 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(123904);
      32w384 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(147456);
      32w416 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(173056);
      32w448 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(200704);
      32w480 &&& 32w4294967264 : approximate_square_912334e5_0_get_value(230400);
      32w512 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(262144);
      32w576 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(331776);
      32w640 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(409600);
      32w704 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(495616);
      32w768 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(589824);
      32w832 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(692224);
      32w896 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(802816);
      32w960 &&& 32w4294967232 : approximate_square_912334e5_0_get_value(921600);
      32w1024 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(1048576);
      32w1152 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(1327104);
      32w1280 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(1638400);
      32w1408 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(1982464);
      32w1536 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(2359296);
      32w1664 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(2768896);
      32w1792 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(3211264);
      32w1920 &&& 32w4294967168 : approximate_square_912334e5_0_get_value(3686400);
      32w2048 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(4194304);
      32w2304 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(5308416);
      32w2560 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(6553600);
      32w2816 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(7929856);
      32w3072 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(9437184);
      32w3328 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(11075584);
      32w3584 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(12845056);
      32w3840 &&& 32w4294967040 : approximate_square_912334e5_0_get_value(14745600);
      32w4096 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(16777216);
      32w4608 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(21233664);
      32w5120 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(26214400);
      32w5632 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(31719424);
      32w6144 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(37748736);
      32w6656 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(44302336);
      32w7168 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(51380224);
      32w7680 &&& 32w4294966784 : approximate_square_912334e5_0_get_value(58982400);
      32w8192 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(67108864);
      32w9216 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(84934656);
      32w10240 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(104857600);
      32w11264 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(126877696);
      32w12288 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(150994944);
      32w13312 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(177209344);
      32w14336 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(205520896);
      32w15360 &&& 32w4294966272 : approximate_square_912334e5_0_get_value(235929600);
      32w16384 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(268435456);
      32w18432 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(339738624);
      32w20480 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(419430400);
      32w22528 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(507510784);
      32w24576 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(603979776);
      32w26624 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(708837376);
      32w28672 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(822083584);
      32w30720 &&& 32w4294965248 : approximate_square_912334e5_0_get_value(943718400);
      32w32768 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(1073741824);
      32w36864 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(1358954496);
      32w40960 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(1677721600);
      32w45056 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(2030043136);
      32w49152 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(2415919104);
      32w53248 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(2835349504);
      32w57344 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(3288334336);
      32w61440 &&& 32w4294963200 : approximate_square_912334e5_0_get_value(3774873600);
      32w65536 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(0);
      32w73728 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(1140850688);
      32w81920 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(2415919104);
      32w90112 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(3825205248);
      32w98304 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(1073741824);
      32w106496 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(2751463424);
      32w114688 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(268435456);
      32w122880 &&& 32w4294959104 : approximate_square_912334e5_0_get_value(2214592512);
      32w131072 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(0);
      32w147456 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(268435456);
      32w163840 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(1073741824);
      32w180224 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(2415919104);
      32w196608 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(0);
      32w212992 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(2415919104);
      32w229376 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(1073741824);
      32w245760 &&& 32w4294950912 : approximate_square_912334e5_0_get_value(268435456);
      32w262144 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(0);
      32w294912 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(1073741824);
      32w327680 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(0);
      32w360448 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(1073741824);
      32w393216 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(0);
      32w425984 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(1073741824);
      32w458752 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(0);
      32w491520 &&& 32w4294934528 : approximate_square_912334e5_0_get_value(1073741824);
      32w524288 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w589824 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w655360 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w720896 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w786432 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w851968 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w917504 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w983040 &&& 32w4294901760 : approximate_square_912334e5_0_get_value(0);
      32w1048576 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1179648 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1310720 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1441792 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1572864 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1703936 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1835008 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w1966080 &&& 32w4294836224 : approximate_square_912334e5_0_get_value(0);
      32w2097152 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w2359296 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w2621440 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w2883584 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w3145728 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w3407872 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w3670016 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w3932160 &&& 32w4294705152 : approximate_square_912334e5_0_get_value(0);
      32w4194304 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w4718592 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w5242880 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w5767168 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w6291456 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w6815744 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w7340032 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w7864320 &&& 32w4294443008 : approximate_square_912334e5_0_get_value(0);
      32w8388608 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w9437184 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w10485760 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w11534336 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w12582912 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w13631488 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w14680064 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w15728640 &&& 32w4293918720 : approximate_square_912334e5_0_get_value(0);
      32w16777216 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w18874368 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w20971520 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w23068672 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w25165824 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w27262976 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w29360128 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w31457280 &&& 32w4292870144 : approximate_square_912334e5_0_get_value(0);
      32w33554432 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w37748736 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w41943040 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w46137344 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w50331648 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w54525952 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w58720256 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w62914560 &&& 32w4290772992 : approximate_square_912334e5_0_get_value(0);
      32w67108864 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w75497472 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w83886080 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w92274688 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w100663296 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w109051904 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w117440512 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w125829120 &&& 32w4286578688 : approximate_square_912334e5_0_get_value(0);
      32w134217728 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w150994944 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w167772160 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w184549376 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w201326592 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w218103808 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w234881024 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w251658240 &&& 32w4278190080 : approximate_square_912334e5_0_get_value(0);
      32w268435456 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w301989888 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w335544320 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w369098752 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w402653184 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w436207616 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w469762048 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w503316480 &&& 32w4261412864 : approximate_square_912334e5_0_get_value(0);
      32w536870912 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w603979776 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w671088640 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w738197504 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w805306368 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w872415232 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w939524096 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w1006632960 &&& 32w4227858432 : approximate_square_912334e5_0_get_value(0);
      32w1073741824 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w1207959552 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w1342177280 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w1476395008 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w1610612736 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w1744830464 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w1879048192 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w2013265920 &&& 32w4160749568 : approximate_square_912334e5_0_get_value(0);
      32w2147483648 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w2415919104 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w2684354560 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w2952790016 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w3221225472 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w3489660928 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w3758096384 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
      32w4026531840 &&& 32w4026531840 : approximate_square_912334e5_0_get_value(0);
    }
  }

  Register<bit<32>,_>(65536, 0) vector_register_1248493297664_0;

  RegisterAction<bit<32>, bit<32>, void>(vector_register_1248493297664_0) vector_register_1248493297664_0_write = {
    void apply(inout bit<32> value) {
      value = meta.vector_register_1248493297664_0_operand;
    }
  };

  action regexec_vector_register_1248493297664_0_write_63915() {
    vector_register_1248493297664_0_write.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1247419555840_0;

  RegisterAction<bit<32>, bit<32>, void>(vector_register_1247419555840_0) vector_register_1247419555840_0_write_4294967295 = {
    void apply(inout bit<32> value) {
      value = 32w4294967295;
    }
  };

  action regexec_vector_register_1247419555840_0_write_4294967295_66699() {
    vector_register_1247419555840_0_write_4294967295.execute((bit<32>)meta.register_index_0);
  }
  Register<bit<8>,_>(65536, 0) vector_register_1246882680832_0;

  RegisterAction<bit<8>, bit<32>, void>(vector_register_1246882680832_0) vector_register_1246882680832_0_write_0 = {
    void apply(inout bit<8> value) {
      value = 8w0;
    }
  };

  action regexec_vector_register_1246882680832_0_write_0_69081() {
    vector_register_1246882680832_0_write_0.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<32>, bit<32>, void>(vector_register_1247151116288_0) vector_register_1247151116288_0_write_69839 = {
    void apply(inout bit<32> value) {
      value = hdr.recirc.f32_0;
    }
  };

  action regexec_vector_register_1247151116288_0_write_69839() {
    vector_register_1247151116288_0_write_69839.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<8>, bit<32>, void>(vector_register_1246077374464_0) vector_register_1246077374464_0_write = {
    void apply(inout bit<8> value) {
      value = meta.vector_register_1246077374464_0_operand;
    }
  };

  action regexec_vector_register_1246077374464_0_write_70453() {
    vector_register_1246077374464_0_write.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1253593575424_0) vector_register_1253593575424_0_update = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = meta.vector_register_1253593575424_0_operand;
    }
  };


  action regexec_vector_register_1253593575424_0_update_70921() {
    meta.vector_reg_value9 = vector_register_1253593575424_0_update.execute((bit<32>)meta.register_index_0);
  }
  action rewrite_84() {
  }


  action regexec_vector_register_1246077374464_0_read_116454() {
    meta.vector_reg_value1 = vector_register_1246077374464_0_read.execute((bit<32>)meta.register_index_0);
  }


  action regexec_vector_register_1253593575424_0_age_below_250000_118539() {
    meta.vector_reg_value11 = vector_register_1253593575424_0_age_below_250000.execute((bit<32>)hash_41_value[15:0], meta.vector_reg_value12);
  }
  action rewrite_104() {
  }


  action regexec_vector_register_1251446091776_0_read_126001() {
    meta.vector_reg_value4 = vector_register_1251446091776_0_read.execute((bit<32>)meta.register_index_0);
  }


  action regexec_vector_register_1253593575424_0_update_911() {
    meta.vector_reg_value9 = vector_register_1253593575424_0_update.execute((bit<32>)meta.register_index_0);
  }


  action regexec_vector_register_1246077374464_0_read_1071() {
    meta.vector_reg_value1 = vector_register_1246077374464_0_read.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<8>, bit<32>, bit<8>>(vector_register_1246882680832_0) vector_register_1246882680832_0_update_1 = {
    void apply(inout bit<8> value, out bit<8> out_value) {
      out_value = value;
      value = 8w1;
    }
  };


  action regexec_vector_register_1246882680832_0_update_1_4808() {
    meta.vector_reg_value16 = vector_register_1246882680832_0_update_1.execute((bit<32>)meta.register_index_0);
  }
  action rewrite_151() {
    hdr.hdr1.data3 = hdr.recirc.f8_0 ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0];
  }
  action rewrite_156() {
    hdr.hdr1.data3 = meta.vector_reg_value1 ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0];
  }

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1251446091776_0) vector_register_1251446091776_0_read_and_add_1 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
      value = value + 16w1;
    }
  };


  action regexec_vector_register_1251446091776_0_read_and_add_1_7988() {
    meta.vector_reg_value4 = vector_register_1251446091776_0_read_and_add_1.execute((bit<32>)meta.register_index_0);
  }
  action vector_register_1251446091776_0_read_and_add_1_sum() {
    meta.reg_sum0 = meta.vector_reg_value4 + 16w1;
  }

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1250372345856_0) vector_register_1250372345856_0_read_and_add = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = value + meta.vector_register_1250372345856_0_operand;
    }
  };


  action regexec_vector_register_1250372345856_0_read_and_add_9914() {
    meta.vector_reg_value18 = vector_register_1250372345856_0_read_and_add.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1249298608128_0) vector_register_1249298608128_0_min = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      if (meta.vector_register_1249298608128_0_operand < value) {
        value = meta.vector_register_1249298608128_0_operand;
      }
      out_value = value;
    }
  };


  action regexec_vector_register_1249298608128_0_min_12401() {
    meta.vector_reg_value5 = vector_register_1249298608128_0_min.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1247956430848_0) vector_register_1247956430848_0_max = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      if (meta.vector_register_1247956430848_0_operand > value) {
        value = meta.vector_register_1247956430848_0_operand;
      }
      out_value = value;
    }
  };


  action regexec_vector_register_1247956430848_0_max_14770() {
    meta.vector_reg_value6 = vector_register_1247956430848_0_max.execute((bit<32>)meta.register_index_0);
  }
  action compute_op_lshr_248_a() {
    meta.op_lshr_248_a_out = (bit<32>)(hdr.hdr1.data1);
  }

  action compute_op_lshr_248() {
    meta.op_lshr_248_out = meta.op_lshr_248_a_out >> 32w0x00000004;
  }


  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1252788273152_0) vector_register_1252788273152_0_read_and_add = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
      value = value + meta.vector_register_1252788273152_0_operand;
    }
  };


  action regexec_vector_register_1252788273152_0_read_and_add_16804() {
    meta.vector_reg_value7 = vector_register_1252788273152_0_read_and_add.execute((bit<32>)meta.register_index_0);
  }
  action vector_register_1252788273152_0_read_and_add_sum() {
    meta.reg_sum1 = meta.vector_reg_value7 + meta.vector_register_1252788273152_0_operand;
  }

  RegisterAction<bit<8>, bit<32>, bit<8>>(vector_register_1252251402240_0) vector_register_1252251402240_0_read_and_add = {
    void apply(inout bit<8> value, out bit<8> out_value) {
      out_value = value;
      value = value + meta.vector_register_1252251402240_0_operand;
    }
  };


  action regexec_vector_register_1252251402240_0_read_and_add_18104() {
    meta.vector_reg_value8 = vector_register_1252251402240_0_read_and_add.execute((bit<32>)meta.register_index_0);
  }
  action vector_register_1252251402240_0_read_and_add_sum() {
    meta.reg_sum2 = meta.vector_reg_value8 + meta.vector_register_1252251402240_0_operand;
  }

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1248493297664_0) vector_register_1248493297664_0_read_and_add = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = value + meta.vector_register_1248493297664_0_operand;
    }
  };


  action regexec_vector_register_1248493297664_0_read_and_add_19465() {
    meta.vector_reg_value23 = vector_register_1248493297664_0_read_and_add.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247419555840_0) vector_register_1247419555840_0_min = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      if (meta.vector_register_1247419555840_0_operand < value) {
        value = meta.vector_register_1247419555840_0_operand;
      }
      out_value = value;
    }
  };


  action regexec_vector_register_1247419555840_0_min_20546() {
    meta.vector_reg_value24 = vector_register_1247419555840_0_min.execute((bit<32>)meta.register_index_0);
  }
  action compute_op_add_250() {
    meta.op_add_250_out = meta.vector_reg_value18 + meta.op_lshr_248_a_out;
  }

  action approximate_square_912334e5_1_get_value(bit<32> v) {
    meta.approximate_square_912334e5_1_out = v;
  }
  table approximate_square_912334e5_1 {
    key = { meta.approximate_square_912334e5_1_key: ternary; }
    actions = { approximate_square_912334e5_1_get_value; }
    size = 267;
    default_action = approximate_square_912334e5_1_get_value(0);
    const entries = {
      32w1 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(1);
      32w2 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(4);
      32w3 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(9);
      32w4 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(16);
      32w5 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(25);
      32w6 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(36);
      32w7 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(49);
      32w8 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(64);
      32w9 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(81);
      32w10 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(100);
      32w11 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(121);
      32w12 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(144);
      32w13 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(169);
      32w14 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(196);
      32w15 &&& 32w4294967295 : approximate_square_912334e5_1_get_value(225);
      32w16 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(256);
      32w18 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(324);
      32w20 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(400);
      32w22 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(484);
      32w24 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(576);
      32w26 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(676);
      32w28 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(784);
      32w30 &&& 32w4294967294 : approximate_square_912334e5_1_get_value(900);
      32w32 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(1024);
      32w36 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(1296);
      32w40 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(1600);
      32w44 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(1936);
      32w48 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(2304);
      32w52 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(2704);
      32w56 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(3136);
      32w60 &&& 32w4294967292 : approximate_square_912334e5_1_get_value(3600);
      32w64 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(4096);
      32w72 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(5184);
      32w80 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(6400);
      32w88 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(7744);
      32w96 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(9216);
      32w104 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(10816);
      32w112 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(12544);
      32w120 &&& 32w4294967288 : approximate_square_912334e5_1_get_value(14400);
      32w128 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(16384);
      32w144 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(20736);
      32w160 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(25600);
      32w176 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(30976);
      32w192 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(36864);
      32w208 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(43264);
      32w224 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(50176);
      32w240 &&& 32w4294967280 : approximate_square_912334e5_1_get_value(57600);
      32w256 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(65536);
      32w288 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(82944);
      32w320 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(102400);
      32w352 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(123904);
      32w384 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(147456);
      32w416 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(173056);
      32w448 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(200704);
      32w480 &&& 32w4294967264 : approximate_square_912334e5_1_get_value(230400);
      32w512 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(262144);
      32w576 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(331776);
      32w640 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(409600);
      32w704 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(495616);
      32w768 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(589824);
      32w832 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(692224);
      32w896 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(802816);
      32w960 &&& 32w4294967232 : approximate_square_912334e5_1_get_value(921600);
      32w1024 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(1048576);
      32w1152 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(1327104);
      32w1280 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(1638400);
      32w1408 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(1982464);
      32w1536 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(2359296);
      32w1664 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(2768896);
      32w1792 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(3211264);
      32w1920 &&& 32w4294967168 : approximate_square_912334e5_1_get_value(3686400);
      32w2048 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(4194304);
      32w2304 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(5308416);
      32w2560 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(6553600);
      32w2816 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(7929856);
      32w3072 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(9437184);
      32w3328 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(11075584);
      32w3584 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(12845056);
      32w3840 &&& 32w4294967040 : approximate_square_912334e5_1_get_value(14745600);
      32w4096 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(16777216);
      32w4608 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(21233664);
      32w5120 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(26214400);
      32w5632 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(31719424);
      32w6144 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(37748736);
      32w6656 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(44302336);
      32w7168 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(51380224);
      32w7680 &&& 32w4294966784 : approximate_square_912334e5_1_get_value(58982400);
      32w8192 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(67108864);
      32w9216 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(84934656);
      32w10240 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(104857600);
      32w11264 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(126877696);
      32w12288 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(150994944);
      32w13312 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(177209344);
      32w14336 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(205520896);
      32w15360 &&& 32w4294966272 : approximate_square_912334e5_1_get_value(235929600);
      32w16384 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(268435456);
      32w18432 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(339738624);
      32w20480 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(419430400);
      32w22528 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(507510784);
      32w24576 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(603979776);
      32w26624 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(708837376);
      32w28672 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(822083584);
      32w30720 &&& 32w4294965248 : approximate_square_912334e5_1_get_value(943718400);
      32w32768 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(1073741824);
      32w36864 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(1358954496);
      32w40960 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(1677721600);
      32w45056 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(2030043136);
      32w49152 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(2415919104);
      32w53248 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(2835349504);
      32w57344 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(3288334336);
      32w61440 &&& 32w4294963200 : approximate_square_912334e5_1_get_value(3774873600);
      32w65536 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(0);
      32w73728 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(1140850688);
      32w81920 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(2415919104);
      32w90112 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(3825205248);
      32w98304 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(1073741824);
      32w106496 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(2751463424);
      32w114688 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(268435456);
      32w122880 &&& 32w4294959104 : approximate_square_912334e5_1_get_value(2214592512);
      32w131072 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(0);
      32w147456 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(268435456);
      32w163840 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(1073741824);
      32w180224 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(2415919104);
      32w196608 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(0);
      32w212992 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(2415919104);
      32w229376 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(1073741824);
      32w245760 &&& 32w4294950912 : approximate_square_912334e5_1_get_value(268435456);
      32w262144 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(0);
      32w294912 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(1073741824);
      32w327680 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(0);
      32w360448 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(1073741824);
      32w393216 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(0);
      32w425984 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(1073741824);
      32w458752 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(0);
      32w491520 &&& 32w4294934528 : approximate_square_912334e5_1_get_value(1073741824);
      32w524288 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w589824 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w655360 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w720896 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w786432 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w851968 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w917504 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w983040 &&& 32w4294901760 : approximate_square_912334e5_1_get_value(0);
      32w1048576 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1179648 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1310720 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1441792 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1572864 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1703936 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1835008 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w1966080 &&& 32w4294836224 : approximate_square_912334e5_1_get_value(0);
      32w2097152 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w2359296 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w2621440 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w2883584 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w3145728 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w3407872 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w3670016 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w3932160 &&& 32w4294705152 : approximate_square_912334e5_1_get_value(0);
      32w4194304 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w4718592 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w5242880 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w5767168 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w6291456 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w6815744 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w7340032 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w7864320 &&& 32w4294443008 : approximate_square_912334e5_1_get_value(0);
      32w8388608 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w9437184 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w10485760 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w11534336 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w12582912 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w13631488 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w14680064 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w15728640 &&& 32w4293918720 : approximate_square_912334e5_1_get_value(0);
      32w16777216 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w18874368 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w20971520 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w23068672 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w25165824 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w27262976 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w29360128 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w31457280 &&& 32w4292870144 : approximate_square_912334e5_1_get_value(0);
      32w33554432 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w37748736 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w41943040 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w46137344 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w50331648 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w54525952 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w58720256 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w62914560 &&& 32w4290772992 : approximate_square_912334e5_1_get_value(0);
      32w67108864 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w75497472 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w83886080 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w92274688 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w100663296 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w109051904 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w117440512 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w125829120 &&& 32w4286578688 : approximate_square_912334e5_1_get_value(0);
      32w134217728 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w150994944 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w167772160 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w184549376 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w201326592 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w218103808 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w234881024 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w251658240 &&& 32w4278190080 : approximate_square_912334e5_1_get_value(0);
      32w268435456 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w301989888 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w335544320 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w369098752 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w402653184 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w436207616 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w469762048 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w503316480 &&& 32w4261412864 : approximate_square_912334e5_1_get_value(0);
      32w536870912 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w603979776 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w671088640 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w738197504 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w805306368 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w872415232 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w939524096 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w1006632960 &&& 32w4227858432 : approximate_square_912334e5_1_get_value(0);
      32w1073741824 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w1207959552 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w1342177280 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w1476395008 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w1610612736 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w1744830464 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w1879048192 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w2013265920 &&& 32w4160749568 : approximate_square_912334e5_1_get_value(0);
      32w2147483648 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w2415919104 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w2684354560 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w2952790016 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w3221225472 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w3489660928 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w3758096384 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
      32w4026531840 &&& 32w4026531840 : approximate_square_912334e5_1_get_value(0);
    }
  }

  action compute_op_add_251() {
    meta.op_add_251_out = meta.vector_reg_value23 + meta.approximate_square_912334e5_0_out;
  }

  action compute_op_shl_252() {
    meta.op_shl_252_out = meta.op_add_251_out << 32w0x00000003;
  }

  bit<32> decision_trees_1240238915584_value = 32w0;

  action regexec_vector_register_1246077374464_0_write_43919() {
    vector_register_1246077374464_0_write.execute((bit<32>)meta.register_index_0);
  }
  action rewrite_184() {
  }
  action compute_op_shl_255() {
    meta.op_shl_255_out = meta.op_add_251_out << 32w0x00000002;
  }


  action regexec_vector_register_1246077374464_0_write_44193() {
    vector_register_1246077374464_0_write.execute(meta.regexec_vector_register_1246077374464_0_write_44193_index0);
  }
  action rewrite_192() {
  }
  action compute_op_shl_258() {
    meta.op_shl_258_out = meta.op_add_251_out << 32w0x00000001;
  }


  action regexec_vector_register_1246077374464_0_write_44473() {
    vector_register_1246077374464_0_write.execute(meta.regexec_vector_register_1246077374464_0_write_44473_index0);
  }
  action rewrite_200() {
  }
  action compute_op_lshr_261() {
    meta.op_lshr_261_out = meta.op_add_251_out >> 32w0x00000001;
  }


  action regexec_vector_register_1246077374464_0_write_77051() {
    vector_register_1246077374464_0_write.execute(meta.regexec_vector_register_1246077374464_0_write_77051_index0);
  }
  action rewrite_208() {
  }
  action compute_op_lshr_264() {
    meta.op_lshr_264_out = meta.op_add_251_out >> 32w0x00000004;
  }


  action regexec_vector_register_1246077374464_0_write_82625() {
    vector_register_1246077374464_0_write.execute(meta.regexec_vector_register_1246077374464_0_write_82625_index0);
  }
  action rewrite_216() {
  }
  action compute_op_lshr_267() {
    meta.op_lshr_267_out = meta.op_add_251_out >> 32w0x00000005;
  }


  action regexec_vector_register_1246077374464_0_write_88527() {
    vector_register_1246077374464_0_write.execute(meta.regexec_vector_register_1246077374464_0_write_88527_index0);
  }
  action rewrite_224() {
  }
  action compute_op_lshr_270() {
    meta.op_lshr_270_out = meta.op_add_251_out >> 32w0x00000007;
  }


  action regexec_vector_register_1246077374464_0_write_99974() {
    vector_register_1246077374464_0_write.execute(meta.regexec_vector_register_1246077374464_0_write_99974_index0);
  }
  action rewrite_232() {
  }
  action rewrite_237() {
    hdr.hdr1.data3 = meta.vector_reg_value1 ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0];
  }
  action rewrite_241() {
  }
  action decision_trees_1240708677632_load_1961() {
    meta.decision_tree_number = 0;
    meta.decision_tree_feature_4[7:0] = (bit<8>)(32w0x00000000);
    meta.decision_tree_feature_5[15:0] = (bit<16>)(32w0x00000000);
    meta.decision_tree_feature_6[15:0] = (bit<16>)((bit<32>)(hdr.hdr3.data0[31:16]));
  }
  action decision_trees_1240708677632_load_111281() {
    meta.decision_tree_number = 0;
    meta.decision_tree_feature_4[7:0] = (bit<8>)(((bit<32>)(hdr.hdr4.data2[31:24])) >> (32w0x00000004));
    meta.decision_tree_feature_5[15:0] = (bit<16>)((bit<32>)(hdr.hdr4.data2[15:0]));
    meta.decision_tree_feature_6[15:0] = (bit<16>)(32w0x00000000);
  }
  action decision_trees_1240708677632_feature_0_set_code(bit<8> code) { meta.decision_tree_code_0[7:0] = code; }
  table decision_trees_1240708677632_feature_0 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data3[23:16]: ternary; }
    actions = { decision_trees_1240708677632_feature_0_set_code; }
    size = 3;
    default_action = decision_trees_1240708677632_feature_0_set_code(0);
  }
  action decision_trees_1240708677632_feature_1_set_code(bit<72> code) { meta.decision_tree_code_1[71:0] = code; }
  table decision_trees_1240708677632_feature_1 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data1: ternary; }
    actions = { decision_trees_1240708677632_feature_1_set_code; }
    size = 109;
    default_action = decision_trees_1240708677632_feature_1_set_code(0);
  }
  action decision_trees_1240708677632_feature_2_set_code(bit<8> code) { meta.decision_tree_code_2[7:0] = code; }
  table decision_trees_1240708677632_feature_2 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data0[7:0]: ternary; }
    actions = { decision_trees_1240708677632_feature_2_set_code; }
    size = 12;
    default_action = decision_trees_1240708677632_feature_2_set_code(0);
  }
  action decision_trees_1240708677632_feature_3_set_code(bit<48> code) { meta.decision_tree_code_3[47:0] = code; }
  table decision_trees_1240708677632_feature_3 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data3[31:24]: ternary; }
    actions = { decision_trees_1240708677632_feature_3_set_code; }
    size = 49;
    default_action = decision_trees_1240708677632_feature_3_set_code(0);
  }
  action decision_trees_1240708677632_feature_4_set_code(bit<8> code) { meta.decision_tree_code_4[7:0] = code; }
  table decision_trees_1240708677632_feature_4 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_4[7:0]: ternary; }
    actions = { decision_trees_1240708677632_feature_4_set_code; }
    size = 5;
    default_action = decision_trees_1240708677632_feature_4_set_code(0);
  }
  action decision_trees_1240708677632_feature_5_set_code(bit<16> code) { meta.decision_tree_code_5[15:0] = code; }
  table decision_trees_1240708677632_feature_5 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_5[15:0]: ternary; }
    actions = { decision_trees_1240708677632_feature_5_set_code; }
    size = 34;
    default_action = decision_trees_1240708677632_feature_5_set_code(0);
  }
  action decision_trees_1240708677632_feature_6_set_code(bit<8> code) { meta.decision_tree_code_6[7:0] = code; }
  table decision_trees_1240708677632_feature_6 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_6[15:0]: ternary; }
    actions = { decision_trees_1240708677632_feature_6_set_code; }
    size = 21;
    default_action = decision_trees_1240708677632_feature_6_set_code(0);
  }
  action decision_trees_1240708677632_tree_set_value(bit<32> value) { decision_trees_1240708677632_value = value; }
  table decision_trees_1240708677632_tree {
    key = {
      meta.decision_tree_number: ternary;
      meta.decision_tree_code_0[7:0]: ternary;
      meta.decision_tree_code_1[71:0]: ternary;
      meta.decision_tree_code_2[7:0]: ternary;
      meta.decision_tree_code_3[47:0]: ternary;
      meta.decision_tree_code_4[7:0]: ternary;
      meta.decision_tree_code_5[15:0]: ternary;
      meta.decision_tree_code_6[7:0]: ternary;
    }
    actions = { decision_trees_1240708677632_tree_set_value; }
    size = 182;
  }
  action decision_trees_1240440242176_load_2207() {
    meta.decision_tree_number = 0;
    meta.decision_tree_feature_4[7:0] = (bit<8>)(32w0x00000000);
    meta.decision_tree_feature_5[15:0] = (bit<16>)(32w0x00000000);
    meta.decision_tree_feature_6[15:0] = (bit<16>)((bit<32>)(hdr.hdr3.data0[31:16]));
  }
  action decision_trees_1240440242176_load_113963() {
    meta.decision_tree_number = 0;
    meta.decision_tree_feature_4[7:0] = (bit<8>)(((bit<32>)(hdr.hdr4.data2[31:24])) >> (32w0x00000004));
    meta.decision_tree_feature_5[15:0] = (bit<16>)((bit<32>)(hdr.hdr4.data2[15:0]));
    meta.decision_tree_feature_6[15:0] = (bit<16>)(32w0x00000000);
  }
  action decision_trees_1240440242176_feature_0_set_code(bit<8> code) { meta.decision_tree_code_0[7:0] = code; }
  table decision_trees_1240440242176_feature_0 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data3[23:16]: ternary; }
    actions = { decision_trees_1240440242176_feature_0_set_code; }
    size = 3;
    default_action = decision_trees_1240440242176_feature_0_set_code(0);
  }
  action decision_trees_1240440242176_feature_1_set_code(bit<96> code) { meta.decision_tree_code_1 = code; }
  table decision_trees_1240440242176_feature_1 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data1: ternary; }
    actions = { decision_trees_1240440242176_feature_1_set_code; }
    size = 154;
    default_action = decision_trees_1240440242176_feature_1_set_code(0);
  }
  action decision_trees_1240440242176_feature_2_set_code(bit<16> code) { meta.decision_tree_code_2[15:0] = code; }
  table decision_trees_1240440242176_feature_2 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data0[7:0]: ternary; }
    actions = { decision_trees_1240440242176_feature_2_set_code; }
    size = 27;
    default_action = decision_trees_1240440242176_feature_2_set_code(0);
  }
  action decision_trees_1240440242176_feature_3_set_code(bit<48> code) { meta.decision_tree_code_3[47:0] = code; }
  table decision_trees_1240440242176_feature_3 {
    key = { meta.decision_tree_number: ternary; hdr.hdr1.data3[31:24]: ternary; }
    actions = { decision_trees_1240440242176_feature_3_set_code; }
    size = 61;
    default_action = decision_trees_1240440242176_feature_3_set_code(0);
  }
  action decision_trees_1240440242176_feature_4_set_code(bit<8> code) { meta.decision_tree_code_4[7:0] = code; }
  table decision_trees_1240440242176_feature_4 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_4[7:0]: ternary; }
    actions = { decision_trees_1240440242176_feature_4_set_code; }
    size = 3;
    default_action = decision_trees_1240440242176_feature_4_set_code(0);
  }
  action decision_trees_1240440242176_feature_5_set_code(bit<40> code) { meta.decision_tree_code_5[39:0] = code; }
  table decision_trees_1240440242176_feature_5 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_5[15:0]: ternary; }
    actions = { decision_trees_1240440242176_feature_5_set_code; }
    size = 98;
    default_action = decision_trees_1240440242176_feature_5_set_code(0);
  }
  action decision_trees_1240440242176_feature_6_set_code(bit<72> code) { meta.decision_tree_code_6[71:0] = code; }
  table decision_trees_1240440242176_feature_6 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_6[15:0]: ternary; }
    actions = { decision_trees_1240440242176_feature_6_set_code; }
    size = 113;
    default_action = decision_trees_1240440242176_feature_6_set_code(0);
  }
  action decision_trees_1240440242176_tree_set_value(bit<32> value) { decision_trees_1240440242176_value = value; hdr.recirc.f32_1 = value; }
  table decision_trees_1240440242176_tree {
    key = {
      meta.decision_tree_number: ternary;
      meta.decision_tree_code_0[7:0]: ternary;
      meta.decision_tree_code_1: ternary;
      meta.decision_tree_code_2[15:0]: ternary;
      meta.decision_tree_code_3[47:0]: ternary;
      meta.decision_tree_code_4[7:0]: ternary;
      meta.decision_tree_code_5[39:0]: ternary;
      meta.decision_tree_code_6[71:0]: ternary;
    }
    actions = { decision_trees_1240440242176_tree_set_value; }
    size = 387;
  }
  action decision_trees_1240238915584_load_39812() {
    meta.decision_tree_number = 4;
    meta.decision_tree_feature_2 = (meta.op_add_250_out) >> (32w0x00000001);
    meta.decision_tree_feature_6 = (meta.op_shl_252_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_load_40191() {
    meta.decision_tree_number = 1;
    meta.decision_tree_feature_2 = (meta.op_add_250_out) >> (32w0x00000002);
    meta.decision_tree_feature_6 = (meta.op_shl_255_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_load_40577() {
    meta.decision_tree_number = 5;
    meta.decision_tree_feature_2 = (meta.op_add_250_out) >> (32w0x00000003);
    meta.decision_tree_feature_6 = (meta.op_shl_258_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_load_76510() {
    meta.decision_tree_number = 2;
    meta.decision_tree_feature_2 = (meta.op_add_250_out) >> (32w0x00000005);
    meta.decision_tree_feature_6 = (meta.op_lshr_261_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_load_82049() {
    meta.decision_tree_number = 3;
    meta.decision_tree_feature_2 = (bit<32>)(meta.op_add_250_out[31:8]);
    meta.decision_tree_feature_6 = (meta.op_lshr_264_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_load_87916() {
    meta.decision_tree_number = 0;
    meta.decision_tree_feature_2 = (meta.op_add_250_out) >> (32w0x00000009);
    meta.decision_tree_feature_6 = (meta.op_lshr_267_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_load_98345() {
    meta.decision_tree_number = 6;
    meta.decision_tree_feature_2 = (meta.op_add_250_out) >> (32w0x0000000b);
    meta.decision_tree_feature_6 = (meta.op_lshr_270_out) - (meta.approximate_square_912334e5_1_out);
  }
  action decision_trees_1240238915584_feature_0_set_code(bit<32> code) { meta.decision_tree_code_0 = code; }
  table decision_trees_1240238915584_feature_0 {
    key = { meta.decision_tree_number: ternary; meta.reg_sum1: ternary; }
    actions = { decision_trees_1240238915584_feature_0_set_code; }
    size = 156;
    default_action = decision_trees_1240238915584_feature_0_set_code(0);
  }
  action decision_trees_1240238915584_feature_1_set_code(bit<24> code) { meta.decision_tree_code_1[23:0] = code; }
  table decision_trees_1240238915584_feature_1 {
    key = { meta.decision_tree_number: ternary; meta.reg_sum2: ternary; }
    actions = { decision_trees_1240238915584_feature_1_set_code; }
    size = 50;
    default_action = decision_trees_1240238915584_feature_1_set_code(0);
  }
  action decision_trees_1240238915584_feature_2_set_code(bit<72> code) { meta.decision_tree_code_2 = code; }
  table decision_trees_1240238915584_feature_2 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_2: ternary; }
    actions = { decision_trees_1240238915584_feature_2_set_code; }
    size = 584;
    default_action = decision_trees_1240238915584_feature_2_set_code(0);
  }
  action decision_trees_1240238915584_feature_3_set_code(bit<80> code) { meta.decision_tree_code_3 = code; }
  table decision_trees_1240238915584_feature_3 {
    key = { meta.decision_tree_number: ternary; meta.vector_reg_value6: ternary; }
    actions = { decision_trees_1240238915584_feature_3_set_code; }
    size = 719;
    default_action = decision_trees_1240238915584_feature_3_set_code(0);
  }
  action decision_trees_1240238915584_feature_4_set_code(bit<48> code) { meta.decision_tree_code_4 = code; }
  table decision_trees_1240238915584_feature_4 {
    key = { meta.decision_tree_number: ternary; meta.vector_reg_value5: ternary; }
    actions = { decision_trees_1240238915584_feature_4_set_code; }
    size = 214;
    default_action = decision_trees_1240238915584_feature_4_set_code(0);
  }
  action decision_trees_1240238915584_feature_5_set_code(bit<72> code) { meta.decision_tree_code_5 = code; }
  table decision_trees_1240238915584_feature_5 {
    key = { meta.decision_tree_number: ternary; meta.vector_reg_value24: ternary; }
    actions = { decision_trees_1240238915584_feature_5_set_code; }
    size = 806;
    default_action = decision_trees_1240238915584_feature_5_set_code(0);
  }
  action decision_trees_1240238915584_feature_6_set_code(bit<80> code) { meta.decision_tree_code_6 = code; }
  table decision_trees_1240238915584_feature_6 {
    key = { meta.decision_tree_number: ternary; meta.decision_tree_feature_6: ternary; }
    actions = { decision_trees_1240238915584_feature_6_set_code; }
    size = 1400;
    default_action = decision_trees_1240238915584_feature_6_set_code(0);
  }
  action decision_trees_1240238915584_tree_set_value(bit<32> value) { decision_trees_1240238915584_value = value; hdr.recirc.f32_2 = value; }
  table decision_trees_1240238915584_tree {
    key = {
      meta.decision_tree_number: ternary;
      meta.decision_tree_code_0: ternary;
      meta.decision_tree_code_1[23:0]: ternary;
      meta.decision_tree_code_2: ternary;
      meta.decision_tree_code_3: ternary;
      meta.decision_tree_code_4: ternary;
      meta.decision_tree_code_5: ternary;
      meta.decision_tree_code_6: ternary;
    }
    actions = { decision_trees_1240238915584_tree_set_value; }
    size = 1703;
  }

  table vector_register_1251446091776_0_tbl {
    key = { meta.vector_register_1251446091776_0_op: exact; }
    actions = { regexec_vector_register_1251446091776_0_write_1_33768; regexec_vector_register_1251446091776_0_read_28275; regexec_vector_register_1251446091776_0_read_126001; regexec_vector_register_1251446091776_0_read_and_add_1_7988; NoAction; }
    const entries = {
      1 : regexec_vector_register_1251446091776_0_write_1_33768();
      2 : regexec_vector_register_1251446091776_0_read_28275();
      3 : regexec_vector_register_1251446091776_0_read_126001();
      4 : regexec_vector_register_1251446091776_0_read_and_add_1_7988();
    }
    default_action = NoAction();
    size = 4;
  }
  table vector_register_1250372345856_0_tbl {
    key = { meta.vector_register_1250372345856_0_op: exact; }
    actions = { regexec_vector_register_1250372345856_0_write_39322; regexec_vector_register_1250372345856_0_read_and_add_9914; NoAction; }
    const entries = {
      1 : regexec_vector_register_1250372345856_0_write_39322();
      2 : regexec_vector_register_1250372345856_0_read_and_add_9914();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1249298608128_0_tbl {
    key = { meta.vector_register_1249298608128_0_op: exact; }
    actions = { regexec_vector_register_1249298608128_0_update_43650; regexec_vector_register_1249298608128_0_min_12401; NoAction; }
    const entries = {
      1 : regexec_vector_register_1249298608128_0_update_43650();
      2 : regexec_vector_register_1249298608128_0_min_12401();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1247956430848_0_tbl {
    key = { meta.vector_register_1247956430848_0_op: exact; }
    actions = { regexec_vector_register_1247956430848_0_update_49006; regexec_vector_register_1247956430848_0_max_14770; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247956430848_0_update_49006();
      2 : regexec_vector_register_1247956430848_0_max_14770();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1252788273152_0_tbl {
    key = { meta.vector_register_1252788273152_0_op: exact; }
    actions = { regexec_vector_register_1252788273152_0_update_54692; regexec_vector_register_1252788273152_0_read_and_add_16804; NoAction; }
    const entries = {
      1 : regexec_vector_register_1252788273152_0_update_54692();
      2 : regexec_vector_register_1252788273152_0_read_and_add_16804();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1252251402240_0_tbl {
    key = { meta.vector_register_1252251402240_0_op: exact; }
    actions = { regexec_vector_register_1252251402240_0_update_59460; regexec_vector_register_1252251402240_0_read_and_add_18104; NoAction; }
    const entries = {
      1 : regexec_vector_register_1252251402240_0_update_59460();
      2 : regexec_vector_register_1252251402240_0_read_and_add_18104();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1248493297664_0_tbl {
    key = { meta.vector_register_1248493297664_0_op: exact; }
    actions = { regexec_vector_register_1248493297664_0_write_63915; regexec_vector_register_1248493297664_0_read_and_add_19465; NoAction; }
    const entries = {
      1 : regexec_vector_register_1248493297664_0_write_63915();
      2 : regexec_vector_register_1248493297664_0_read_and_add_19465();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1247419555840_0_tbl {
    key = { meta.vector_register_1247419555840_0_op: exact; }
    actions = { regexec_vector_register_1247419555840_0_write_4294967295_66699; regexec_vector_register_1247419555840_0_min_20546; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247419555840_0_write_4294967295_66699();
      2 : regexec_vector_register_1247419555840_0_min_20546();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1246882680832_0_tbl {
    key = { meta.vector_register_1246882680832_0_op: exact; }
    actions = { regexec_vector_register_1246882680832_0_write_0_69081; regexec_vector_register_1246882680832_0_update_1_4808; NoAction; }
    const entries = {
      1 : regexec_vector_register_1246882680832_0_write_0_69081();
      2 : regexec_vector_register_1246882680832_0_update_1_4808();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1247151116288_0_tbl {
    key = { meta.vector_register_1247151116288_0_op: exact; }
    actions = { regexec_vector_register_1247151116288_0_write_69839; regexec_vector_register_1247151116288_0_read_306; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247151116288_0_write_69839();
      2 : regexec_vector_register_1247151116288_0_read_306();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1246077374464_0_tbl {
    key = { meta.vector_register_1246077374464_0_op: exact; }
    actions = { regexec_vector_register_1246077374464_0_write_70453; regexec_vector_register_1246077374464_0_write_43919; regexec_vector_register_1246077374464_0_read_2426; regexec_vector_register_1246077374464_0_read_116454; regexec_vector_register_1246077374464_0_read_1071; NoAction; }
    const entries = {
      1 : regexec_vector_register_1246077374464_0_write_70453();
      2 : regexec_vector_register_1246077374464_0_write_43919();
      3 : regexec_vector_register_1246077374464_0_read_2426();
      4 : regexec_vector_register_1246077374464_0_read_116454();
      5 : regexec_vector_register_1246077374464_0_read_1071();
    }
    default_action = NoAction();
    size = 5;
  }
  table vector_register_1253593575424_0_tbl {
    key = { meta.vector_register_1253593575424_0_op: exact; }
    actions = { regexec_vector_register_1253593575424_0_update_70921; regexec_vector_register_1253593575424_0_update_911; NoAction; }
    const entries = {
      1 : regexec_vector_register_1253593575424_0_update_70921();
      2 : regexec_vector_register_1253593575424_0_update_911();
    }
    default_action = NoAction();
    size = 2;
  }
  apply {
    meta.time_low = ig_intr_md.ingress_mac_tstamp[15:0];
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data1[15:0] + 14;
    }

    ingress_port_to_nf_dev.apply();

    ig_tm_md.bypass_egress = 1;


    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

      if (hdr.recirc.code_path == 0) {
        // EP node  33768:VectorRegisterUpdate
        // BDD node 61:vector_return
        meta.regexec_vector_register_1251446091776_0_write_1_33768_index0 = (hdr.recirc.f32_0) & (32w0x0000ffff);
        meta.vector_register_1250372345856_0_operand = (bit<32>)(hdr.hdr1.data1);
        meta.vector_register_1249298608128_0_operand = hdr.hdr1.data1;
        meta.vector_register_1247956430848_0_operand = hdr.hdr1.data1;
        meta.register_index_0 = (bit<16>)(meta.regexec_vector_register_1251446091776_0_write_1_33768_index0);
        meta.vector_register_1251446091776_0_op = 1;
        // EP node  36442:Ignore
        // BDD node 62:vector_borrow
        // EP node  39322:VectorRegisterUpdate
        // BDD node 63:vector_return
        meta.vector_register_1250372345856_0_op = 1;
        // EP node  42059:Ignore
        // BDD node 64:vector_borrow
        // EP node  43650:VectorRegisterModify
        // BDD node 65:vector_return
        meta.vector_register_1249298608128_0_op = 1;
        // EP node  46050:Ignore
        // BDD node 66:vector_borrow
        // EP node  49006:VectorRegisterModify
        // BDD node 67:vector_return
        meta.vector_register_1247956430848_0_op = 1;
        // EP node  51761:Ignore
        // BDD node 68:vector_borrow
        // EP node  54692:VectorRegisterModify
        // BDD node 69:vector_return
        if (((bit<32>)(hdr.hdr1.data1))[31:4] == 28w3) {
          meta.vector_register_1252788273152_0_operand = 1;
        } else {
          meta.vector_register_1252788273152_0_operand = 0;
        }
        meta.vector_register_1252788273152_0_op = 1;
        // EP node  56922:Ignore
        // BDD node 70:vector_borrow
        // EP node  59460:VectorRegisterModify
        // BDD node 71:vector_return
        if (((bit<32>)(hdr.hdr1.data1))[31:4] == 28w5) {
          meta.vector_register_1252251402240_0_operand = 1;
        } else {
          meta.vector_register_1252251402240_0_operand = 0;
        }
        meta.approximate_square_912334e5_0_key = (bit<32>)hdr.hdr1.data1[15:2];
        meta.vector_register_1252251402240_0_op = 1;
        meta.vector_register_1246077374464_0_operand = hdr.recirc.f32_1[7:0];
        meta.vector_register_1248493297664_0_op = 1;
        // EP node  64941:Ignore
        // BDD node 75:vector_borrow
        // EP node  66699:VectorRegisterUpdate
        // BDD node 76:vector_return
        meta.vector_register_1247419555840_0_op = 1;
        // EP node  67593:Ignore
        // BDD node 77:vector_borrow
        // EP node  69081:VectorRegisterUpdate
        // BDD node 78:vector_return
        meta.vector_register_1246882680832_0_op = 1;
        // EP node  69839:VectorRegisterUpdate
        // BDD node 79:vector_return
        meta.vector_register_1247151116288_0_op = 1;
        // EP node  70453:VectorRegisterUpdate
        // BDD node 80:vector_return
        meta.vector_register_1246077374464_0_op = 1;
        // EP node  70921:VectorRegisterModify
        // BDD node 81:vector_return
        @in_hash { meta.vector_register_1253593575424_0_operand = (meta.time[25:0] ++ meta.time_low[15:10]); }
        meta.vector_register_1253593575424_0_op = 1;
        // EP node  72943:ModifyHeader
        // BDD node 84:packet_return_chunk
        rewrite_84();
        @in_hash { hdr.hdr1.data3 = hdr.recirc.f32_1[7:0] ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0]; }
        // EP node  73893:Forward
        // BDD node 86:FORWARD
        nf_dev[15:0] = meta.dev[15:0];
        vector_register_1247151116288_0_tbl.apply();
        vector_register_1246077374464_0_tbl.apply();
        vector_register_1253593575424_0_tbl.apply();
        vector_register_1251446091776_0_tbl.apply();
        vector_register_1250372345856_0_tbl.apply();
        vector_register_1249298608128_0_tbl.apply();
        vector_register_1247956430848_0_tbl.apply();
        vector_register_1252788273152_0_tbl.apply();
        vector_register_1252251402240_0_tbl.apply();
        // EP node  60747:Ignore
        // BDD node 72:vector_borrow
        // EP node  62753:ApproximateSquare
        // BDD node 73:approximate_square
        approximate_square_912334e5_0.apply();
        // EP node  63915:VectorRegisterUpdate
        // BDD node 74:vector_return
        meta.vector_register_1248493297664_0_operand = meta.approximate_square_912334e5_0_out;
        vector_register_1248493297664_0_tbl.apply();
        vector_register_1247419555840_0_tbl.apply();
        vector_register_1246882680832_0_tbl.apply();
      } else if (hdr.recirc.code_path == 1) {
        // EP node  95207:CacheTablePut
        // BDD node 148:cache_put
        meta.cache_table_1239902846976_digest_key_32b_0 = hdr.hdr1.data5;
        meta.cache_table_1239902846976_digest_key_32b_1 = hdr.hdr1.data4;
        meta.cache_table_1239902846976_digest_key_16b_2 = hdr.hdr2.data0[15:0];
        meta.cache_table_1239902846976_digest_key_16b_3 = hdr.hdr2.data0[31:16];
        meta.cache_table_1239902846976_digest_key_8b_4 = hdr.hdr1.data3[23:16];
        meta.cache_table_1239902846976_digest_value = (bit<32>)(hdr.recirc.f8_0);
        ig_dprsr_md.digest_type = 1;
        // EP node  97759:ModifyHeader
        // BDD node 151:packet_return_chunk
        rewrite_151();
        // EP node  99973:Forward
        // BDD node 153:FORWARD
        nf_dev[15:0] = meta.dev[15:0];
      } else if (hdr.recirc.code_path == 2) {
        // EP node  43919:VectorRegisterUpdate
        // BDD node 182:vector_return
        meta.vector_register_1246077374464_0_operand = hdr.recirc.f32_2[7:0];
        meta.regexec_vector_register_1246077374464_0_write_43919_index0 = (hdr.recirc.f32_0) & (32w0x0000ffff);
        meta.register_index_0 = (bit<16>)(meta.regexec_vector_register_1246077374464_0_write_43919_index0);
        meta.vector_register_1246077374464_0_op = 2;
        // EP node  49548:ModifyHeader
        // BDD node 184:packet_return_chunk
        rewrite_184();
        @in_hash { hdr.hdr1.data3 = hdr.recirc.f32_2[7:0] ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0]; }
        // EP node  55254:Forward
        // BDD node 186:FORWARD
        nf_dev[15:0] = meta.dev[15:0];
        vector_register_1246077374464_0_tbl.apply();
      }
    } else {

      // EP node  0:ParserExtraction
      // BDD node 31:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  5:ParserCondition
        // BDD node 32:if
        if (meta.pc_32 == 1) {
          // EP node  6:Then
          // BDD node 32:if
          // EP node  16:ParserExtraction
          // BDD node 33:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  43:ParserCondition
            // BDD node 34:if
            if (meta.pc_34 == 1) {
              // EP node  44:Then
              // BDD node 34:if
              // EP node  109865:ParserReject
              // BDD node 37:DROP
            } else {
              // EP node  45:Else
              // BDD node 34:if
              // EP node  71:ParserExtraction
              // BDD node 38:packet_borrow_next_chunk
              if(hdr.hdr2.isValid()) {
                // EP node  119:CacheTableLookup
                // BDD node 39:cache_get
                meta.key_32b_0 = hdr.hdr1.data4;
                meta.key_32b_1 = hdr.hdr1.data5;
                meta.key_16b_2 = hdr.hdr2.data0[31:16];
                meta.key_16b_3 = hdr.hdr2.data0[15:0];
                meta.key_8b_4 = hdr.hdr1.data3[23:16];
                meta.hit0 = cache_table_1239902846976_table_39.apply().hit;
                // EP node  183:If
                // BDD node 40:if
                meta.hash_41_in0 = hdr.hdr2.data0[31:16];
                meta.hash_41_in1 = hdr.hdr2.data0[15:0];
                hash_41_calc();
                if (meta.pc_44 == 1) {
                  if (meta.pc_45 == 1) {
                    if (hdr.hdr3.isValid()) {
                      decision_trees_1240708677632_load_1961();
                      decision_trees_1240708677632_feature_0.apply();
                      decision_trees_1240708677632_feature_1.apply();
                      decision_trees_1240708677632_feature_2.apply();
                      decision_trees_1240708677632_feature_3.apply();
                      decision_trees_1240708677632_feature_4.apply();
                      decision_trees_1240708677632_feature_5.apply();
                      decision_trees_1240708677632_feature_6.apply();
                      decision_trees_1240708677632_tree.apply();
                      decision_trees_1240440242176_load_2207();
                      decision_trees_1240440242176_feature_0.apply();
                      decision_trees_1240440242176_feature_1.apply();
                      decision_trees_1240440242176_feature_2.apply();
                      decision_trees_1240440242176_feature_3.apply();
                      decision_trees_1240440242176_feature_4.apply();
                      decision_trees_1240440242176_feature_5.apply();
                      decision_trees_1240440242176_feature_6.apply();
                      decision_trees_1240440242176_tree.apply();
                    }
                  }
                } else {
                  if (meta.pc_92 == 1) {
                    if (hdr.hdr4.isValid()) {
                      decision_trees_1240708677632_load_111281();
                      decision_trees_1240708677632_feature_0.apply();
                      decision_trees_1240708677632_feature_1.apply();
                      decision_trees_1240708677632_feature_2.apply();
                      decision_trees_1240708677632_feature_3.apply();
                      decision_trees_1240708677632_feature_4.apply();
                      decision_trees_1240708677632_feature_5.apply();
                      decision_trees_1240708677632_feature_6.apply();
                      decision_trees_1240708677632_tree.apply();
                      decision_trees_1240440242176_load_113963();
                      decision_trees_1240440242176_feature_0.apply();
                      decision_trees_1240440242176_feature_1.apply();
                      decision_trees_1240440242176_feature_2.apply();
                      decision_trees_1240440242176_feature_3.apply();
                      decision_trees_1240440242176_feature_4.apply();
                      decision_trees_1240440242176_feature_5.apply();
                      decision_trees_1240440242176_feature_6.apply();
                      decision_trees_1240440242176_tree.apply();
                    }
                  }
                }
                if (!meta.hit0){
                  // EP node  184:Then
                  // BDD node 40:if
                  // EP node  227:HashObj
                  // BDD node 41:hash_obj_symmetric
                  bit<32> hll_hash0 = hash_41_value;
                  // EP node  306:VectorRegisterLookup
                  // BDD node 42:vector_borrow
                  meta.vector_register_1247151116288_0_op = 2;
                  // EP node  376:If
                  // BDD node 43:if
                  compute_op_lshr_246();
                  vector_register_1247151116288_0_tbl.apply();
                  if ((meta.vector_reg_value0) != (hll_hash0)){
                    // EP node  377:Then
                    // BDD node 43:if
                    // EP node  1306:ParserCondition
                    // BDD node 44:if
                    if (meta.pc_44 == 1) {
                      // EP node  1307:Then
                      // BDD node 44:if
                      // EP node  1460:ParserCondition
                      // BDD node 45:if
                      if (meta.pc_45 == 1) {
                        // EP node  1461:Then
                        // BDD node 45:if
                        // EP node  1660:ParserExtraction
                        // BDD node 46:packet_borrow_next_chunk
                        if(hdr.hdr3.isValid()) {
                          // EP node  1961:DecisionTreePredict
                          // BDD node 47:decision_tree_predict
                          // EP node  2207:DecisionTreePredict
                          // BDD node 48:decision_tree_predict
                          // EP node  2426:VectorRegisterLookup
                          // BDD node 49:vector_borrow
                          meta.vector_register_1246077374464_0_op = 3;
                          // EP node  2616:VectorRegisterLookup
                          // BDD node 50:vector_borrow
                          @in_hash { meta.vector_register_1253593575424_0_operand = (meta.time[25:0] ++ meta.time_low[15:10]); }
                          regexec_vector_register_1253593575424_0_age_below_250000_2616();
                          vector_register_1246077374464_0_tbl.apply();
                          // EP node  2812:ArithmeticOp
                          // BDD node 246:op_lshr
                          // EP node  3013:If
                          // BDD node 51:if
                          if ((((decision_trees_1240708677632_value[7:0]) <= (8w0x32))) || (((meta.vector_reg_value1) <= (8w0x32)) && ((meta.vector_reg_value2) == (8w0x01)))) {
                            // EP node  3014:Then
                            // BDD node 51:if
                            // EP node  3229:Ignore
                            // BDD node 52:vector_return
                            // EP node  3453:Ignore
                            // BDD node 53:vector_return
                            // EP node  3640:Ignore
                            // BDD node 54:vector_return
                            // EP node  4258:ModifyHeader
                            // BDD node 57:packet_return_chunk
                            rewrite_57();
                            @in_hash { hdr.hdr1.data3 = decision_trees_1240440242176_value[7:0] ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0]; }
                            // EP node  4560:Forward
                            // BDD node 59:FORWARD
                            nf_dev[15:0] = meta.dev[15:0];
                          } else {
                            // EP node  3015:Else
                            // BDD node 51:if
                            // EP node  28275:VectorRegisterLookup
                            // BDD node 60:vector_borrow
                            fwd_op = fwd_op_t.RECIRCULATE;
                            meta.vector_register_1251446091776_0_op = 2;
                            // EP node  31077:Recirculate
                            // BDD node 61:vector_return
                            build_recirc_hdr(0);
                            hdr.recirc.f32_0 = hll_hash0;
                            vector_register_1251446091776_0_tbl.apply();
                          }
                        }
                      } else {
                        // EP node  1462:Else
                        // BDD node 45:if
                        // EP node  105214:Ignore
                        // BDD node 87:vector_return
                        // EP node  117713:Drop
                        // BDD node 91:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    } else {
                      // EP node  1308:Else
                      // BDD node 44:if
                      // EP node  104608:ParserCondition
                      // BDD node 92:if
                      if (meta.pc_92 == 1) {
                        // EP node  104609:Then
                        // BDD node 92:if
                        // EP node  107617:ParserExtraction
                        // BDD node 93:packet_borrow_next_chunk
                        if(hdr.hdr4.isValid()) {
                          // EP node  111281:DecisionTreePredict
                          // BDD node 94:decision_tree_predict
                          // EP node  113963:DecisionTreePredict
                          // BDD node 95:decision_tree_predict
                          // EP node  116454:VectorRegisterLookup
                          // BDD node 96:vector_borrow
                          meta.vector_register_1246077374464_0_op = 4;
                          // EP node  118539:VectorRegisterLookup
                          // BDD node 97:vector_borrow
                          @in_hash { meta.vector_register_1253593575424_0_operand = (meta.time[25:0] ++ meta.time_low[15:10]); }
                          regexec_vector_register_1253593575424_0_age_below_250000_118539();
                          vector_register_1246077374464_0_tbl.apply();
                          // EP node  120010:ArithmeticOp
                          // BDD node 247:op_lshr
                          // EP node  121071:If
                          // BDD node 98:if
                          if ((((decision_trees_1240708677632_value[7:0]) <= (8w0x32))) || (((meta.vector_reg_value1) <= (8w0x32)) && ((meta.vector_reg_value11) == (8w0x01)))) {
                            // EP node  121072:Then
                            // BDD node 98:if
                            // EP node  122147:Ignore
                            // BDD node 99:vector_return
                            // EP node  126877:Ignore
                            // BDD node 100:vector_return
                            // EP node  130821:Ignore
                            // BDD node 101:vector_return
                            // EP node  133922:ModifyHeader
                            // BDD node 104:packet_return_chunk
                            rewrite_104();
                            @in_hash { hdr.hdr1.data3 = decision_trees_1240440242176_value[7:0] ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0]; }
                            // EP node  135370:Forward
                            // BDD node 106:FORWARD
                            nf_dev[15:0] = meta.dev[15:0];
                          } else {
                            // EP node  121073:Else
                            // BDD node 98:if
                            // EP node  126001:VectorRegisterLookup
                            // BDD node 107:vector_borrow
                            fwd_op = fwd_op_t.FORWARD_TO_CPU;
                            meta.vector_register_1251446091776_0_op = 3;
                            // EP node  130352:SendToController
                            // BDD node 108:vector_return
                            build_cpu_hdr(0);
                            @in_hash { hdr.cpu.time = meta.time; }
                            @in_hash { hdr.cpu.time_low = meta.time_low; }
                            hdr.cpu.vector_reg_value0 = meta.vector_reg_value0;
                            hdr.cpu.vector_reg_value10 = meta.vector_reg_value1;
                            hdr.cpu.op_lshr_246_out = (bit<64>)meta.op_lshr_246_out;
                            hdr.cpu.vector_reg_value12 = meta.vector_reg_value12;
                            hdr.cpu.decision_trees_1240708677632_value = decision_trees_1240708677632_value;
                            hdr.cpu.decision_trees_1240440242176_value = decision_trees_1240440242176_value;
                            hdr.cpu.hll_hash0 = hll_hash0;
                            hdr.cpu.dev = meta.dev;
                            vector_register_1251446091776_0_tbl.apply();
                          }
                        }
                      } else {
                        // EP node  104610:Else
                        // BDD node 92:if
                        // EP node  108431:Ignore
                        // BDD node 134:vector_return
                        // EP node  119175:Drop
                        // BDD node 138:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    }
                  } else {
                    // EP node  378:Else
                    // BDD node 43:if
                    // EP node  512:Ignore
                    // BDD node 139:vector_return
                    // EP node  658:Ignore
                    // BDD node 140:vector_borrow
                    // EP node  911:VectorRegisterModify
                    // BDD node 141:vector_return
                    @in_hash { meta.vector_register_1253593575424_0_operand = (meta.time[25:0] ++ meta.time_low[15:10]); }
                    meta.vector_register_1253593575424_0_op = 2;
                    // EP node  1071:VectorRegisterLookup
                    // BDD node 142:vector_borrow
                    meta.vector_register_1246077374464_0_op = 5;
                    vector_register_1246077374464_0_tbl.apply();
                    vector_register_1253593575424_0_tbl.apply();
                    // EP node  1217:If
                    // BDD node 143:if
                    if ((8w0x32) < (meta.vector_reg_value1)){
                      // EP node  1218:Then
                      // BDD node 143:if
                      // EP node  4607:Ignore
                      // BDD node 144:vector_borrow
                      // EP node  4808:VectorRegisterModify
                      // BDD node 145:vector_return
                      meta.vector_register_1246882680832_0_op = 2;
                      vector_register_1246882680832_0_tbl.apply();
                      // EP node  5061:If
                      // BDD node 146:if
                      if ((8w0x00) == (meta.vector_reg_value16)){
                        // EP node  5062:Then
                        // BDD node 146:if
                        // EP node  92320:Ignore
                        // BDD node 149:vector_return
                        // EP node  94223:Recirculate
                        // BDD node 148:cache_put
                        fwd_op = fwd_op_t.RECIRCULATE;
                        build_recirc_hdr(1);
                        hdr.recirc.f8_0 = meta.vector_reg_value1;
                      } else {
                        // EP node  5063:Else
                        // BDD node 146:if
                        // EP node  5230:Ignore
                        // BDD node 154:vector_return
                        // EP node  5734:ModifyHeader
                        // BDD node 156:packet_return_chunk
                        rewrite_156();
                        // EP node  6090:Forward
                        // BDD node 158:FORWARD
                        nf_dev[15:0] = meta.dev[15:0];
                      }
                    } else {
                      // EP node  1219:Else
                      // BDD node 143:if
                      // EP node  6675:Ignore
                      // BDD node 159:vector_borrow
                      // EP node  7988:VectorRegisterModify
                      // BDD node 160:vector_return
                      meta.vector_register_1251446091776_0_op = 4;
                      // EP node  8665:Ignore
                      // BDD node 161:vector_borrow
                      // EP node  9914:VectorRegisterModify
                      // BDD node 162:vector_return
                      meta.vector_register_1250372345856_0_operand = (bit<32>)(hdr.hdr1.data1);
                      meta.vector_register_1249298608128_0_operand = hdr.hdr1.data1;
                      meta.vector_register_1250372345856_0_op = 2;
                      // EP node  10558:Ignore
                      // BDD node 163:vector_borrow
                      // EP node  11735:Ignore
                      // BDD node 164:min
                      // EP node  12401:VectorRegisterModify
                      // BDD node 165:vector_return
                      meta.vector_register_1249298608128_0_op = 2;
                      // EP node  13018:Ignore
                      // BDD node 166:vector_borrow
                      // EP node  14133:Ignore
                      // BDD node 167:max
                      // EP node  14770:VectorRegisterModify
                      // BDD node 168:vector_return
                      meta.vector_register_1247956430848_0_operand = hdr.hdr1.data1;
                      meta.vector_register_1247956430848_0_op = 2;
                      // EP node  15354:Ignore
                      // BDD node 169:vector_borrow
                      // EP node  16331:ArithmeticOp
                      // BDD node 248:op_lshr
                      compute_op_lshr_248_a();
                      compute_op_lshr_248();
                      // EP node  16804:VectorRegisterModify
                      // BDD node 170:vector_return
                      if ((32w0x00000003) == (meta.op_lshr_248_out)) {
                        meta.vector_register_1252788273152_0_operand = 1;
                      } else {
                        meta.vector_register_1252788273152_0_operand = 0;
                      }
                      meta.vector_register_1252788273152_0_op = 2;
                      // EP node  17283:Ignore
                      // BDD node 171:vector_borrow
                      // EP node  18104:VectorRegisterModify
                      // BDD node 172:vector_return
                      if ((32w0x00000005) == (meta.op_lshr_248_out)) {
                        meta.vector_register_1252251402240_0_operand = 1;
                      } else {
                        meta.vector_register_1252251402240_0_operand = 0;
                      }
                      meta.vector_register_1252251402240_0_op = 2;
                      // EP node  18529:Ignore
                      // BDD node 173:vector_borrow
                      // EP node  19098:ApproximateSquare
                      // BDD node 174:approximate_square
                      meta.approximate_square_912334e5_0_key = (meta.op_lshr_248_a_out) >> (32w0x00000002);
                      meta.vector_register_1247419555840_0_operand = (meta.op_lshr_246_out[31:0]) - (meta.vector_reg_value9);
                      meta.vector_register_1248493297664_0_op = 2;
                      // EP node  19766:Ignore
                      // BDD node 176:vector_borrow
                      // EP node  20143:ArithmeticOp
                      // BDD node 249:op_lshr
                      // EP node  20307:Ignore
                      // BDD node 177:min
                      // EP node  20546:VectorRegisterModify
                      // BDD node 178:vector_return
                      meta.vector_register_1247419555840_0_op = 2;
                      vector_register_1251446091776_0_tbl.apply();
                      vector_register_1251446091776_0_read_and_add_1_sum();
                      vector_register_1250372345856_0_tbl.apply();
                      // EP node  20939:If
                      // BDD node 179:if
                      compute_op_add_250();
                      vector_register_1249298608128_0_tbl.apply();
                      meta.reg_result0 = (bit<32>)(meta.vector_reg_value5);
                      vector_register_1247956430848_0_tbl.apply();
                      meta.reg_result1 = (bit<32>)(meta.vector_reg_value6);
                      vector_register_1252788273152_0_tbl.apply();
                      vector_register_1252788273152_0_read_and_add_sum();
                      vector_register_1252251402240_0_tbl.apply();
                      vector_register_1252251402240_0_read_and_add_sum();
                      approximate_square_912334e5_0.apply();
                      // EP node  19465:VectorRegisterModify
                      // BDD node 175:vector_return
                      meta.vector_register_1248493297664_0_operand = meta.approximate_square_912334e5_0_out;
                      vector_register_1248493297664_0_tbl.apply();
                      compute_op_add_251();
                      vector_register_1247419555840_0_tbl.apply();
                      if ((16w0x0001) == (meta.vector_reg_value4)){
                        // EP node  20940:Then
                        // BDD node 179:if
                        // EP node  28702:ArithmeticOp
                        // BDD node 250:op_add
                        // EP node  31308:ApproximateSquare
                        // BDD node 180:approximate_square
                        meta.approximate_square_912334e5_1_key = (meta.op_add_250_out) >> (32w0x00000001);
                        // EP node  34226:ArithmeticOp
                        // BDD node 251:op_add
                        compute_op_shl_252();
                        // EP node  42564:Recirculate
                        // BDD node 182:vector_return
                        fwd_op = fwd_op_t.RECIRCULATE;
                        build_recirc_hdr(2);
                        hdr.recirc.f32_0 = hll_hash0;
                        approximate_square_912334e5_1.apply();
                        // EP node  37030:ArithmeticOp
                        // BDD node 252:op_shl
                        // EP node  39812:DecisionTreePredict
                        // BDD node 181:decision_tree_predict
                        decision_trees_1240238915584_load_39812();
                        decision_trees_1240238915584_feature_0.apply();
                        decision_trees_1240238915584_feature_1.apply();
                        decision_trees_1240238915584_feature_2.apply();
                        decision_trees_1240238915584_feature_3.apply();
                        decision_trees_1240238915584_feature_4.apply();
                        decision_trees_1240238915584_feature_5.apply();
                        decision_trees_1240238915584_feature_6.apply();
                        decision_trees_1240238915584_tree.apply();
                      } else {
                        // EP node  20941:Else
                        // BDD node 179:if
                        // EP node  21270:If
                        // BDD node 187:if
                        if ((16w0x0003) == (meta.vector_reg_value4)){
                          // EP node  21271:Then
                          // BDD node 187:if
                          // EP node  29136:ArithmeticOp
                          // BDD node 253:op_add
                          // EP node  31757:ApproximateSquare
                          // BDD node 188:approximate_square
                          meta.approximate_square_912334e5_1_key = (meta.op_add_250_out) >> (32w0x00000002);
                          // EP node  34581:ArithmeticOp
                          // BDD node 254:op_add
                          compute_op_shl_255();
                          // EP node  43097:Recirculate
                          // BDD node 190:vector_return
                          fwd_op = fwd_op_t.RECIRCULATE;
                          build_recirc_hdr(2);
                          hdr.recirc.f32_0 = hll_hash0;
                          approximate_square_912334e5_1.apply();
                          // EP node  37397:ArithmeticOp
                          // BDD node 255:op_shl
                          // EP node  40191:DecisionTreePredict
                          // BDD node 189:decision_tree_predict
                          decision_trees_1240238915584_load_40191();
                          decision_trees_1240238915584_feature_0.apply();
                          decision_trees_1240238915584_feature_1.apply();
                          decision_trees_1240238915584_feature_2.apply();
                          decision_trees_1240238915584_feature_3.apply();
                          decision_trees_1240238915584_feature_4.apply();
                          decision_trees_1240238915584_feature_5.apply();
                          decision_trees_1240238915584_feature_6.apply();
                          decision_trees_1240238915584_tree.apply();
                        } else {
                          // EP node  21272:Else
                          // BDD node 187:if
                          // EP node  21617:If
                          // BDD node 195:if
                          if ((16w0x0007) == (meta.vector_reg_value4)){
                            // EP node  21618:Then
                            // BDD node 195:if
                            // EP node  29578:ArithmeticOp
                            // BDD node 256:op_add
                            // EP node  32214:ApproximateSquare
                            // BDD node 196:approximate_square
                            meta.approximate_square_912334e5_1_key = (meta.op_add_250_out) >> (32w0x00000003);
                            // EP node  34943:ArithmeticOp
                            // BDD node 257:op_add
                            compute_op_shl_258();
                            // EP node  43370:Recirculate
                            // BDD node 198:vector_return
                            fwd_op = fwd_op_t.RECIRCULATE;
                            build_recirc_hdr(2);
                            hdr.recirc.f32_0 = hll_hash0;
                            approximate_square_912334e5_1.apply();
                            // EP node  37771:ArithmeticOp
                            // BDD node 258:op_shl
                            // EP node  40577:DecisionTreePredict
                            // BDD node 197:decision_tree_predict
                            decision_trees_1240238915584_load_40577();
                            decision_trees_1240238915584_feature_0.apply();
                            decision_trees_1240238915584_feature_1.apply();
                            decision_trees_1240238915584_feature_2.apply();
                            decision_trees_1240238915584_feature_3.apply();
                            decision_trees_1240238915584_feature_4.apply();
                            decision_trees_1240238915584_feature_5.apply();
                            decision_trees_1240238915584_feature_6.apply();
                            decision_trees_1240238915584_tree.apply();
                          } else {
                            // EP node  21619:Else
                            // BDD node 195:if
                            // EP node  21980:If
                            // BDD node 203:if
                            if ((16w0x001f) == (meta.vector_reg_value4)){
                              // EP node  21981:Then
                              // BDD node 203:if
                              // EP node  74354:ArithmeticOp
                              // BDD node 259:op_add
                              // EP node  74850:ApproximateSquare
                              // BDD node 204:approximate_square
                              meta.approximate_square_912334e5_1_key = (meta.op_add_250_out) >> (32w0x00000005);
                              // EP node  75503:ArithmeticOp
                              // BDD node 260:op_add
                              compute_op_lshr_261();
                              // EP node  76859:Recirculate
                              // BDD node 206:vector_return
                              fwd_op = fwd_op_t.RECIRCULATE;
                              build_recirc_hdr(2);
                              hdr.recirc.f32_0 = hll_hash0;
                              approximate_square_912334e5_1.apply();
                              // EP node  76005:ArithmeticOp
                              // BDD node 261:op_lshr
                              // EP node  76510:DecisionTreePredict
                              // BDD node 205:decision_tree_predict
                              decision_trees_1240238915584_load_76510();
                              decision_trees_1240238915584_feature_0.apply();
                              decision_trees_1240238915584_feature_1.apply();
                              decision_trees_1240238915584_feature_2.apply();
                              decision_trees_1240238915584_feature_3.apply();
                              decision_trees_1240238915584_feature_4.apply();
                              decision_trees_1240238915584_feature_5.apply();
                              decision_trees_1240238915584_feature_6.apply();
                              decision_trees_1240238915584_tree.apply();
                            } else {
                              // EP node  21982:Else
                              // BDD node 203:if
                              // EP node  22359:If
                              // BDD node 211:if
                              if ((16w0x00ff) == (meta.vector_reg_value4)){
                                // EP node  22360:Then
                                // BDD node 211:if
                                // EP node  79760:ArithmeticOp
                                // BDD node 262:op_add
                                // EP node  80287:ApproximateSquare
                                // BDD node 212:approximate_square
                                meta.approximate_square_912334e5_1_key = (bit<32>)(meta.op_add_250_out[31:8]);
                                // EP node  80980:ArithmeticOp
                                // BDD node 263:op_add
                                compute_op_lshr_264();
                                // EP node  82420:Recirculate
                                // BDD node 214:vector_return
                                fwd_op = fwd_op_t.RECIRCULATE;
                                build_recirc_hdr(2);
                                hdr.recirc.f32_0 = hll_hash0;
                                approximate_square_912334e5_1.apply();
                                // EP node  81513:ArithmeticOp
                                // BDD node 264:op_lshr
                                // EP node  82049:DecisionTreePredict
                                // BDD node 213:decision_tree_predict
                                decision_trees_1240238915584_load_82049();
                                decision_trees_1240238915584_feature_0.apply();
                                decision_trees_1240238915584_feature_1.apply();
                                decision_trees_1240238915584_feature_2.apply();
                                decision_trees_1240238915584_feature_3.apply();
                                decision_trees_1240238915584_feature_4.apply();
                                decision_trees_1240238915584_feature_5.apply();
                                decision_trees_1240238915584_feature_6.apply();
                                decision_trees_1240238915584_tree.apply();
                              } else {
                                // EP node  22361:Else
                                // BDD node 211:if
                                // EP node  22754:If
                                // BDD node 219:if
                                if ((16w0x01ff) == (meta.vector_reg_value4)){
                                  // EP node  22755:Then
                                  // BDD node 219:if
                                  // EP node  85494:ArithmeticOp
                                  // BDD node 265:op_add
                                  // EP node  86052:ApproximateSquare
                                  // BDD node 220:approximate_square
                                  meta.approximate_square_912334e5_1_key = (meta.op_add_250_out) >> (32w0x00000009);
                                  // EP node  86785:ArithmeticOp
                                  // BDD node 266:op_add
                                  compute_op_lshr_267();
                                  // EP node  88309:Recirculate
                                  // BDD node 222:vector_return
                                  fwd_op = fwd_op_t.RECIRCULATE;
                                  build_recirc_hdr(2);
                                  hdr.recirc.f32_0 = hll_hash0;
                                  approximate_square_912334e5_1.apply();
                                  // EP node  87349:ArithmeticOp
                                  // BDD node 267:op_lshr
                                  // EP node  87916:DecisionTreePredict
                                  // BDD node 221:decision_tree_predict
                                  decision_trees_1240238915584_load_87916();
                                  decision_trees_1240238915584_feature_0.apply();
                                  decision_trees_1240238915584_feature_1.apply();
                                  decision_trees_1240238915584_feature_2.apply();
                                  decision_trees_1240238915584_feature_3.apply();
                                  decision_trees_1240238915584_feature_4.apply();
                                  decision_trees_1240238915584_feature_5.apply();
                                  decision_trees_1240238915584_feature_6.apply();
                                  decision_trees_1240238915584_tree.apply();
                                } else {
                                  // EP node  22756:Else
                                  // BDD node 219:if
                                  // EP node  23351:If
                                  // BDD node 227:if
                                  if ((16w0x07ff) == (meta.vector_reg_value4)){
                                    // EP node  23352:Then
                                    // BDD node 227:if
                                    // EP node  93246:ArithmeticOp
                                    // BDD node 268:op_add
                                    // EP node  94611:ApproximateSquare
                                    // BDD node 228:approximate_square
                                    meta.approximate_square_912334e5_1_key = (meta.op_add_250_out) >> (32w0x0000000b);
                                    // EP node  95968:ArithmeticOp
                                    // BDD node 269:op_add
                                    compute_op_lshr_270();
                                    // EP node  99357:Recirculate
                                    // BDD node 230:vector_return
                                    fwd_op = fwd_op_t.RECIRCULATE;
                                    build_recirc_hdr(2);
                                    hdr.recirc.f32_0 = hll_hash0;
                                    approximate_square_912334e5_1.apply();
                                    // EP node  97152:ArithmeticOp
                                    // BDD node 270:op_lshr
                                    // EP node  98345:DecisionTreePredict
                                    // BDD node 229:decision_tree_predict
                                    decision_trees_1240238915584_load_98345();
                                    decision_trees_1240238915584_feature_0.apply();
                                    decision_trees_1240238915584_feature_1.apply();
                                    decision_trees_1240238915584_feature_2.apply();
                                    decision_trees_1240238915584_feature_3.apply();
                                    decision_trees_1240238915584_feature_4.apply();
                                    decision_trees_1240238915584_feature_5.apply();
                                    decision_trees_1240238915584_feature_6.apply();
                                    decision_trees_1240238915584_tree.apply();
                                  } else {
                                    // EP node  23353:Else
                                    // BDD node 227:if
                                    // EP node  23682:Ignore
                                    // BDD node 235:vector_return
                                    // EP node  24648:ModifyHeader
                                    // BDD node 237:packet_return_chunk
                                    rewrite_237();
                                    // EP node  25328:Forward
                                    // BDD node 239:FORWARD
                                    nf_dev[15:0] = meta.dev[15:0];
                                  }
                                }
                              }
                            }
                          }
                        }
                      }
                    }
                  }
                } else {
                  // EP node  185:Else
                  // BDD node 40:if
                  // EP node  26035:ModifyHeader
                  // BDD node 241:packet_return_chunk
                  rewrite_241();
                  @in_hash { hdr.hdr1.data3 = cache_table_1239902846976_table_39_get_value_param0[7:0] ++ hdr.hdr1.data3[23:16] ++ hdr.hdr1.data3[15:8] ++ hdr.hdr1.data3[7:0]; }
                  // EP node  26655:Forward
                  // BDD node 243:FORWARD
                  nf_dev[15:0] = meta.dev[15:0];
                }
              }
            }
          }
        } else {
          // EP node  7:Else
          // BDD node 32:if
          // EP node  106019:ParserReject
          // BDD node 245:DROP
        }
      }
    }

    forwarding_tbl.apply();
    if (meta.leaving != 0) {
      hdr.recirc.setInvalid();
    }
    if (meta.leaving == 0) {
      hdr.cpu.setInvalid();
    }
  }
}

control IngressDeparser(
  packet_out pkt,
  inout synapse_ingress_headers_t hdr,
  in    synapse_ingress_metadata_t meta,
  in    ingress_intrinsic_metadata_for_deparser_t ig_dprsr_md
) {
  Digest<cache_table_1239902846976_digest_hdr>() cache_table_1239902846976_digest;

  apply {
    if (ig_dprsr_md.digest_type == 1) {
      cache_table_1239902846976_digest.pack({
        meta.cache_table_1239902846976_digest_key_32b_0,
        meta.cache_table_1239902846976_digest_key_32b_1,
        meta.cache_table_1239902846976_digest_key_16b_2,
        meta.cache_table_1239902846976_digest_key_16b_3,
        meta.cache_table_1239902846976_digest_key_8b_4,
        meta.cache_table_1239902846976_digest_value,
      });
    }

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
