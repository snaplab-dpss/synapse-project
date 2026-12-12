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
  bit<16> data1;
  bit<16> data2;
  bit<32> data3;
  bit<16> data4;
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
}
struct vector_register_1249835474944_0_pair_t {
  bit<32> lo;
  bit<32> hi;
}



struct synapse_ingress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  cuckoo_h cuckoo;

  hdr0_h hdr0;
  hdr1_h hdr1;
  hdr2_h hdr2;

}

struct synapse_ingress_metadata_t {
  bit<8> vector_register_1253056708608_0_op;
  bit<16> register_index_0;
  bit<8> vector_register_1251982962688_0_op;
  bit<16> register_index_1;
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<16> hash_69_in0;
  bit<16> hash_69_in1;
  bit<4> vector_register_1249835474944_0_read_conditional_write_142_tests;
  bit<8> vector_reg_value0;
  bit<8> vector_reg_value1;
  bit<32> op_lshr_131_out;
  bit<32> vector_register_1248761733120_0_operand;
  bit<8> vector_reg_value2;
  bit<32> vector_reg_value3;
  bit<32> regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0;
  bit<32> vector_reg_value4;
  bit<32> reg_incr0;
  bit<32> reg_new0;
  bit<32> vector_register_1253056708608_0_operand;
  bit<32> vector_reg_value5;
  bool hit0;
  bit<32> vector_reg_value6;
  bit<32> reg_incr1;
  bit<16> reg_incr_index0;
  bit<32> reg_new1;
  bit<32> vector_register_1251982962688_0_operand;
  bit<32> vector_reg_value7;
  bool hit1;
  bit<16> pkt_len;
  bit<1> pc_65;
  bit<1> pc_67;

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
    meta.pc_65 = 0;
    meta.pc_67 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_65;
  }
  state parser_65 {
    transition parser_65_0;
  }
  state parser_65_0 {
    transition select (hdr.hdr0.data4) {
      16w0x0800: parser_66;
      default: parser_130;
    }
  }
  state parser_66 {
    meta.pc_65 = 1;
    pkt.extract(hdr.hdr1);
    transition parser_67;
  }
  state parser_130 {
    transition reject;
  }
  state parser_67 {
    transition parser_67_0;
  }
  state parser_67_0 {
    transition select (hdr.hdr1.data2[23:16]) {
      8w0x06: parser_68;
      8w0x11: parser_68;
      default: parser_128;
    }
  }
  state parser_68 {
    meta.pc_67 = 1;
    pkt.extract(hdr.hdr2);
    transition parser_109;
  }
  state parser_128 {
    transition reject;
  }
  state parser_109 {
    transition accept;
  }

}


@pa_no_overlay("ingress", "meta.regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0")
@pa_solitary("ingress", "meta.pc_65")
@pa_solitary("ingress", "meta.pc_67")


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

  @symmetric("hdr.hdr1.data3", "hdr.hdr1.data4")
  @symmetric("meta.hash_69_in0", "meta.hash_69_in1")
  Hash<bit<32>>(HashAlgorithm_t.CRC32) hash_69;
  @symmetric("hdr.hdr1.data3", "hdr.hdr1.data4")
  @symmetric("meta.hash_69_in0", "meta.hash_69_in1")
  Hash<bit<16>>(HashAlgorithm_t.CRC32) hash_69_low16;
  bit<32> hash_69_value;
  action hash_69_calc() {
    hash_69_value = hash_69.get({
      hdr.hdr1.data3,
      hdr.hdr1.data4,
      meta.hash_69_in0,
      meta.hash_69_in1,
      hdr.hdr1.data2[23:16]
      });
    meta.register_index_1 = hash_69_low16.get({
      hdr.hdr1.data3,
      hdr.hdr1.data4,
      meta.hash_69_in0,
      meta.hash_69_in1,
      hdr.hdr1.data2[23:16]
      });
  }
  Register<vector_register_1249835474944_0_pair_t,_>(32768) vector_register_1249835474944_0_part0;
  Register<vector_register_1249835474944_0_pair_t,_>(32768) vector_register_1249835474944_0_part1;

  RegisterAction<vector_register_1249835474944_0_pair_t, bit<32>, bit<4>>(vector_register_1249835474944_0_part0) vector_register_1249835474944_0_read_conditional_write_142_part0 = {
    void apply(inout vector_register_1249835474944_0_pair_t value, out bit<4> tests) {
      bool test_0 = (value.lo) != (hash_69_value);
      bool test_1 = ((meta.time) - (value.hi)) < (32w0x00003b9a);
      tests = this.predicate(test_0, test_1);
      if (!test_0 || !test_1) {
        value.lo = hash_69_value;
        value.hi = meta.time;
      }
    }
  };
  RegisterAction<vector_register_1249835474944_0_pair_t, bit<32>, bit<4>>(vector_register_1249835474944_0_part1) vector_register_1249835474944_0_read_conditional_write_142_part1 = {
    void apply(inout vector_register_1249835474944_0_pair_t value, out bit<4> tests) {
      bool test_0 = (value.lo) != (hash_69_value);
      bool test_1 = ((meta.time) - (value.hi)) < (32w0x00003b9a);
      tests = this.predicate(test_0, test_1);
      if (!test_0 || !test_1) {
        value.lo = hash_69_value;
        value.hi = meta.time;
      }
    }
  };

  action vector_register_1249835474944_0_read_conditional_write_142_decode_set(bit<8> test_0, bit<8> test_1) {
    meta.vector_reg_value0 = test_0;
    meta.vector_reg_value1 = test_1;
  }
  table vector_register_1249835474944_0_read_conditional_write_142_decode {
    key = { meta.vector_register_1249835474944_0_read_conditional_write_142_tests: exact; }
    actions = { vector_register_1249835474944_0_read_conditional_write_142_decode_set; }
    const entries = { 1: vector_register_1249835474944_0_read_conditional_write_142_decode_set(0, 0); 2: vector_register_1249835474944_0_read_conditional_write_142_decode_set(1, 0); 4: vector_register_1249835474944_0_read_conditional_write_142_decode_set(0, 1); 8: vector_register_1249835474944_0_read_conditional_write_142_decode_set(1, 1); }
    const default_action = vector_register_1249835474944_0_read_conditional_write_142_decode_set(0, 0);
    size = 4;
  }
  action regexec_vector_register_1249835474944_0_read_conditional_write_142_part0() {
    meta.vector_register_1249835474944_0_read_conditional_write_142_tests = vector_register_1249835474944_0_read_conditional_write_142_part0.execute((bit<32>)hash_69_value[14:0]);
  }
  action regexec_vector_register_1249835474944_0_read_conditional_write_142_part1() {
    meta.vector_register_1249835474944_0_read_conditional_write_142_tests = vector_register_1249835474944_0_read_conditional_write_142_part1.execute((bit<32>)hash_69_value[14:0]);
  }
  action compute_op_lshr_131() {
    meta.op_lshr_131_out = hash_69_value >> 32w0x00000010;
  }

  Register<bit<32>,_>(65536, 0) vector_register_1248761733120_0;

  RegisterAction2<bit<32>, bit<32>, bit<8>, bit<32>>(vector_register_1248761733120_0) vector_register_1248761733120_0_age_below_15258_and_store = {
    void apply(inout bit<32> value, out bit<8> out_value, out bit<32> cell) {
      cell = value;
      if (meta.vector_register_1248761733120_0_operand - value < 32w15258) {
        out_value = 1;
      } else {
        out_value = 0;
      }
      value = meta.vector_register_1248761733120_0_operand;
    }
  };

  action regexec_vector_register_1248761733120_0_age_below_15258_and_store_339() {
    meta.vector_reg_value2 = vector_register_1248761733120_0_age_below_15258_and_store.execute(meta.regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0, meta.vector_reg_value3);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1246614245376_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1246614245376_0) vector_register_1246614245376_0_read_conditional_write_396 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      if (((meta.vector_reg_value2) == (8w0x01)) && ((32w0x0000000e) != (value))) {
        value = (32w0x00000001) + (value);
      } else {
        value = 32w0x00000001;
      }
    }
  };

  action regexec_vector_register_1246614245376_0_read_conditional_write_396() {
    meta.vector_reg_value4 = vector_register_1246614245376_0_read_conditional_write_396.execute(meta.regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1253056708608_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1253056708608_0) vector_register_1253056708608_0_add_value_601 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = value + meta.reg_incr0;
      out_value = value;
    }
  };

  action regexec_vector_register_1253056708608_0_add_value_601() {
    meta.reg_new0 = vector_register_1253056708608_0_add_value_601.execute((bit<32>)meta.register_index_0);
  }

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1253056708608_0) vector_register_1253056708608_0_update = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = meta.vector_register_1253056708608_0_operand;
    }
  };


  action regexec_vector_register_1253056708608_0_update_1119() {
    meta.reg_new0 = vector_register_1253056708608_0_update.execute((bit<32>)meta.register_index_0);
  }
  bit<32> lpm_1240373133312_set_value_param0 = 32w0;
  action lpm_1240373133312_set_value(bit<32> _lpm_1240373133312_set_value_param0) {
    lpm_1240373133312_set_value_param0 = _lpm_1240373133312_set_value_param0;
  }

  bit<8> lpm_1240373133312_key_0 = 8w0;
  table lpm_1240373133312 {
    key = {
      lpm_1240373133312_key_0: ternary;
      meta.vector_reg_value4: ternary;
      meta.reg_new0: ternary;
    }
    actions = { lpm_1240373133312_set_value; }
    size = 28;
  }
  action rewrite_92() {
    hdr.hdr0.data3 = 32w0xabababab;
    hdr.hdr0.data2 = 16w0xabab;
  }
  Register<bit<32>,_>(65536, 0) vector_register_1247687987200_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_read_conditional_write_2285 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      if (((meta.vector_reg_value1) == (8w0x01)) && ((32w0x0000000e) != (value))) {
        value = (32w0x00000001) + (value);
      } else {
        value = 32w0x00000001;
      }
    }
  };

  action regexec_vector_register_1247687987200_0_read_conditional_write_2285() {
    meta.vector_reg_value6 = vector_register_1247687987200_0_read_conditional_write_2285.execute((bit<32>)hash_69_value[15:0]);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1251982962688_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1251982962688_0) vector_register_1251982962688_0_add_value_3758 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = value + meta.reg_incr1;
      out_value = value;
    }
  };

  action regexec_vector_register_1251982962688_0_add_value_3758() {
    meta.reg_new1 = vector_register_1251982962688_0_add_value_3758.execute((bit<32>)meta.register_index_1);
  }

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1251982962688_0) vector_register_1251982962688_0_update = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = meta.vector_register_1251982962688_0_operand;
    }
  };


  action regexec_vector_register_1251982962688_0_update_3946() {
    meta.reg_new1 = vector_register_1251982962688_0_update.execute((bit<32>)meta.register_index_1);
  }
  bit<32> lpm_1240708677632_set_value_param0 = 32w0;
  action lpm_1240708677632_set_value(bit<32> _lpm_1240708677632_set_value_param0) {
    lpm_1240708677632_set_value_param0 = _lpm_1240708677632_set_value_param0;
  }

  bit<8> lpm_1240708677632_key_0 = 8w0;
  table lpm_1240708677632 {
    key = {
      lpm_1240708677632_key_0: ternary;
      meta.vector_reg_value6: ternary;
      meta.reg_new1: ternary;
    }
    actions = { lpm_1240708677632_set_value; }
    size = 28;
  }
  action rewrite_118() {
    hdr.hdr0.data3 = 32w0xabababab;
    hdr.hdr0.data2 = 16w0xabab;
  }

  table vector_register_1253056708608_0_tbl {
    key = { meta.vector_register_1253056708608_0_op: exact; }
    actions = { regexec_vector_register_1253056708608_0_add_value_601; regexec_vector_register_1253056708608_0_update_1119; NoAction; }
    const entries = {
      1 : regexec_vector_register_1253056708608_0_add_value_601();
      2 : regexec_vector_register_1253056708608_0_update_1119();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1251982962688_0_tbl {
    key = { meta.vector_register_1251982962688_0_op: exact; }
    actions = { regexec_vector_register_1251982962688_0_add_value_3758; regexec_vector_register_1251982962688_0_update_3946; NoAction; }
    const entries = {
      1 : regexec_vector_register_1251982962688_0_add_value_3758();
      2 : regexec_vector_register_1251982962688_0_update_3946();
    }
    default_action = NoAction();
    size = 2;
  }
  apply {
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data0[15:0] + 14;
    }

    ingress_port_to_nf_dev.apply();


    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

    } else {

      // EP node  0:ParserExtraction
      // BDD node 64:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  5:ParserCondition
        // BDD node 65:if
        if (meta.pc_65 == 1) {
          // EP node  6:Then
          // BDD node 65:if
          // EP node  16:ParserExtraction
          // BDD node 66:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  38:ParserCondition
            // BDD node 67:if
            if (meta.pc_67 == 1) {
              // EP node  39:Then
              // BDD node 67:if
              // EP node  58:ParserExtraction
              // BDD node 68:packet_borrow_next_chunk
              if(hdr.hdr2.isValid()) {
                // EP node  88:HashObj
                // BDD node 69:hash_obj_symmetric
                meta.hash_69_in0 = hdr.hdr2.data0[31:16];
                meta.hash_69_in1 = hdr.hdr2.data0[15:0];
                hash_69_calc();
                bit<32> hll_hash0 = hash_69_value;
                // EP node  142:VectorRegisterConditionalUpdate
                // BDD node 70:vector_borrow
                if (hash_69_value[15:15] == 0) {
                  regexec_vector_register_1249835474944_0_read_conditional_write_142_part0();
                } else {
                  regexec_vector_register_1249835474944_0_read_conditional_write_142_part1();
                }
                vector_register_1249835474944_0_read_conditional_write_142_decode.apply();
                // EP node  191:If
                // BDD node 71:if
                bool cond0 = false;
                if ((meta.vector_reg_value0) == (8w0x01)){
                  if ((meta.vector_reg_value1) == (8w0x01)){
                    cond0 = true;
                  }
                }
                if (cond0) {
                  // EP node  192:Then
                  // BDD node 71:if
                  // EP node  238:ArithmeticOp
                  // BDD node 131:op_lshr
                  compute_op_lshr_131();
                  // EP node  339:VectorRegisterTestAndUpdate
                  // BDD node 73:vector_borrow
                  meta.vector_register_1248761733120_0_operand = meta.time;
                  meta.regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0 = (meta.op_lshr_131_out) & (32w0x0000ffff);
                  regexec_vector_register_1248761733120_0_age_below_15258_and_store_339();
                  // EP node  396:VectorRegisterConditionalUpdate
                  // BDD node 75:vector_borrow
                  regexec_vector_register_1246614245376_0_read_conditional_write_396();
                  // EP node  456:If
                  // BDD node 76:if
                  bool cond1 = false;
                  if ((meta.vector_reg_value2) == (8w0x01)){
                    if ((32w0x0000000e) != (meta.vector_reg_value4)){
                      cond1 = true;
                    }
                  }
                  if (cond1) {
                    // EP node  457:Then
                    // BDD node 76:if
                    // EP node  505:Ignore
                    // BDD node 78:vector_borrow
                    // EP node  601:VectorRegisterUpdate
                    // BDD node 79:vector_return
                    meta.reg_incr0 = (bit<32>)(hdr.hdr1.data0[15:0]);
                    nf_dev[15:0] = meta.dev[15:0];
                    meta.register_index_0 = (bit<16>)(meta.regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0);
                    meta.vector_register_1253056708608_0_op = 1;
                    // EP node  938:Forward
                    // BDD node 83:FORWARD
                    vector_register_1253056708608_0_tbl.apply();
                  } else {
                    // EP node  458:Else
                    // BDD node 76:if
                    // EP node  963:Ignore
                    // BDD node 85:vector_borrow
                    // EP node  1119:VectorRegisterModify
                    // BDD node 86:vector_return
                    meta.vector_register_1253056708608_0_operand = (bit<32>)(hdr.hdr1.data0[15:0]);
                    meta.register_index_0 = (bit<16>)(meta.regexec_vector_register_1248761733120_0_age_below_15258_and_store_339_index0);
                    meta.vector_register_1253056708608_0_op = 2;
                    vector_register_1253056708608_0_tbl.apply();
                    // EP node  1282:If
                    // BDD node 87:if
                    if ((32w0x00000000) != (meta.vector_reg_value4)){
                      // EP node  1283:Then
                      // BDD node 87:if
                      // EP node  1351:LPMLookup
                      // BDD node 88:lpm_lookup
                      lpm_1240373133312_key_0 = hdr.hdr1.data2[23:16];
                      meta.hit0 = lpm_1240373133312.apply().hit;
                      // EP node  1781:If
                      // BDD node 91:if
                      if (!meta.hit0){
                        // EP node  1782:Then
                        // BDD node 91:if
                        // EP node  2550:ModifyHeader
                        // BDD node 92:packet_return_chunk
                        rewrite_92();
                        // EP node  3123:Forward
                        // BDD node 93:FORWARD
                        nf_dev[15:0] = meta.dev[15:0];
                      } else {
                        // EP node  1783:Else
                        // BDD node 91:if
                        // EP node  2012:Forward
                        // BDD node 95:FORWARD
                        nf_dev[15:0] = meta.dev[15:0];
                      }
                    } else {
                      // EP node  1284:Else
                      // BDD node 87:if
                      // EP node  4138:Forward
                      // BDD node 99:FORWARD
                      nf_dev[15:0] = meta.dev[15:0];
                    }
                  }
                } else {
                  // EP node  193:Else
                  // BDD node 71:if
                  // EP node  2285:VectorRegisterConditionalUpdate
                  // BDD node 101:vector_borrow
                  regexec_vector_register_1247687987200_0_read_conditional_write_2285();
                  // EP node  2863:If
                  // BDD node 102:if
                  bool cond2 = false;
                  if ((meta.vector_reg_value1) == (8w0x01)){
                    if ((32w0x0000000e) != (meta.vector_reg_value6)){
                      cond2 = true;
                    }
                  }
                  if (cond2) {
                    // EP node  2864:Then
                    // BDD node 102:if
                    // EP node  3248:Ignore
                    // BDD node 104:vector_borrow
                    // EP node  3758:VectorRegisterUpdate
                    // BDD node 105:vector_return
                    meta.reg_incr1 = (bit<32>)(hdr.hdr1.data0[15:0]);
                    meta.reg_incr_index0 = (bit<16>)((hll_hash0) & (32w0x0000ffff));
                    nf_dev[15:0] = meta.dev[15:0];
                    meta.register_index_1 = (bit<16>)(meta.reg_incr_index0);
                    meta.vector_register_1251982962688_0_op = 1;
                    // EP node  5678:Forward
                    // BDD node 109:FORWARD
                    vector_register_1251982962688_0_tbl.apply();
                  } else {
                    // EP node  2865:Else
                    // BDD node 102:if
                    // EP node  3428:Ignore
                    // BDD node 111:vector_borrow
                    // EP node  3946:VectorRegisterModify
                    // BDD node 112:vector_return
                    meta.vector_register_1251982962688_0_operand = (bit<32>)(hdr.hdr1.data0[15:0]);
                    meta.vector_register_1251982962688_0_op = 2;
                    vector_register_1251982962688_0_tbl.apply();
                    // EP node  4476:If
                    // BDD node 113:if
                    if ((32w0x00000000) != (meta.vector_reg_value6)){
                      // EP node  4477:Then
                      // BDD node 113:if
                      // EP node  4747:LPMLookup
                      // BDD node 114:lpm_lookup
                      lpm_1240708677632_key_0 = hdr.hdr1.data2[23:16];
                      meta.hit1 = lpm_1240708677632.apply().hit;
                      // EP node  6226:If
                      // BDD node 117:if
                      if (!meta.hit1){
                        // EP node  6227:Then
                        // BDD node 117:if
                        // EP node  6573:ModifyHeader
                        // BDD node 118:packet_return_chunk
                        rewrite_118();
                        // EP node  6953:Forward
                        // BDD node 119:FORWARD
                        nf_dev[15:0] = meta.dev[15:0];
                      } else {
                        // EP node  6228:Else
                        // BDD node 117:if
                        // EP node  7069:Forward
                        // BDD node 121:FORWARD
                        nf_dev[15:0] = meta.dev[15:0];
                      }
                    } else {
                      // EP node  4478:Else
                      // BDD node 113:if
                      // EP node  6405:Forward
                      // BDD node 125:FORWARD
                      nf_dev[15:0] = meta.dev[15:0];
                    }
                  }
                }
              }
            } else {
              // EP node  40:Else
              // BDD node 67:if
              // EP node  3205:ParserReject
              // BDD node 128:DROP
            }
          }
        } else {
          // EP node  7:Else
          // BDD node 65:if
          // EP node  2677:ParserReject
          // BDD node 130:DROP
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

    ig_tm_md.bypass_egress = 1;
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
