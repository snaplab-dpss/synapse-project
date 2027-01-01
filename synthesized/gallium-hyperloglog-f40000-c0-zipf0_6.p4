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
  bit<32> find_first_set_bit_9063044a_0_out;
  bit<32> vector_reg_value0;
  bit<32> dev;
  bit<32> min_14;
  bit<32> quotient0;
  bit<32> vector_reg_value2;
  bit<32> hll_hash0;

}

header recirc_h {
  bit<16> code_path;
  bit<16> ingress_port;
  bit<32> dev;


};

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


struct synapse_ingress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  cuckoo_h cuckoo;
  egress_state_h egress_state;

  hdr0_h hdr0;
  hdr1_h hdr1;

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
  bit<32> find_first_set_bit_9063044a_0_key;
  bit<32> find_first_set_bit_9063044a_0_out;
  bit<32> vector_reg_value0;
  bit<32> regexec_vector_register_1249835474944_0_read_298_index0;
  bit<32> difference0;
  bit<32> min_14;
  bit<32> power_of_two_ff2d99cd_0_key;
  bit<32> power_of_two_ff2d99cd_0_out;
  bit<32> power_of_two_ff2d99cd_1_key;
  bit<32> power_of_two_ff2d99cd_1_out;
  bit<32> op_sub_85_out;
  bit<32> vector_register_1247687987200_0_operand;
  bit<32> vector_reg_value1;
  bit<32> op_add_86_out;
  bit<32> divide_19_denom;
  bit<32> vector_reg_value2;
  bool cond0;
  bit<32> ln_5c875c9c_0_key;
  bit<32> ln_5c875c9c_0_out;
  bit<16> pkt_len;
  bit<1> pc_7;
  bit<1> to_egress;

}

struct synapse_egress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  egress_state_h egress_state;

  hdr0_h hdr0;
  hdr1_h hdr1;

}

struct synapse_egress_metadata_t {
  bit<32> hdr_val0;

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
    pkt.extract(hdr.egress_state);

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
    meta.pc_7 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_7;
  }
  state parser_7 {
    transition parser_7_0;
  }
  state parser_7_0 {
    transition select (hdr.hdr0.data4) {
      16w0x0800: parser_8;
      default: parser_84;
    }
  }
  state parser_8 {
    meta.pc_7 = 1;
    pkt.extract(hdr.hdr1);
    transition parser_34;
  }
  state parser_84 {
    transition reject;
  }
  state parser_34 {
    transition accept;
  }

}


@pa_no_overlay("ingress", "meta.regexec_vector_register_1249835474944_0_read_298_index0")
@pa_no_overlay("ingress", "meta.cond0")
@pa_solitary("ingress", "meta.pc_7")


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

  Hash<bit<32>>(HashAlgorithm_t.CRC32) hash_9;
  bit<32> hash_9_value;
  action hash_9_calc() {
    hash_9_value = hash_9.get({
      hdr.hdr1.data3[31:24],
      hdr.hdr1.data3[23:16],
      hdr.hdr1.data3[15:8],
      hdr.hdr1.data3[7:0],
      hdr.hdr1.data4[31:24],
      hdr.hdr1.data4[23:16],
      hdr.hdr1.data4[15:8],
      hdr.hdr1.data4[7:0]
      });
  }
  action find_first_set_bit_9063044a_0_get_value(bit<32> v) {
    meta.find_first_set_bit_9063044a_0_out = v;
  }
  table find_first_set_bit_9063044a_0 {
    key = { meta.find_first_set_bit_9063044a_0_key: ternary; }
    actions = { find_first_set_bit_9063044a_0_get_value; }
    size = 37;
    default_action = find_first_set_bit_9063044a_0_get_value(0);
    const entries = {
      32w1 &&& 32w1 : find_first_set_bit_9063044a_0_get_value(1);
      32w2 &&& 32w3 : find_first_set_bit_9063044a_0_get_value(2);
      32w4 &&& 32w7 : find_first_set_bit_9063044a_0_get_value(3);
      32w8 &&& 32w15 : find_first_set_bit_9063044a_0_get_value(4);
      32w16 &&& 32w31 : find_first_set_bit_9063044a_0_get_value(5);
      32w32 &&& 32w63 : find_first_set_bit_9063044a_0_get_value(6);
      32w64 &&& 32w127 : find_first_set_bit_9063044a_0_get_value(7);
      32w128 &&& 32w255 : find_first_set_bit_9063044a_0_get_value(8);
      32w256 &&& 32w511 : find_first_set_bit_9063044a_0_get_value(9);
      32w512 &&& 32w1023 : find_first_set_bit_9063044a_0_get_value(10);
      32w1024 &&& 32w2047 : find_first_set_bit_9063044a_0_get_value(11);
      32w2048 &&& 32w4095 : find_first_set_bit_9063044a_0_get_value(12);
      32w4096 &&& 32w8191 : find_first_set_bit_9063044a_0_get_value(13);
      32w8192 &&& 32w16383 : find_first_set_bit_9063044a_0_get_value(14);
      32w16384 &&& 32w32767 : find_first_set_bit_9063044a_0_get_value(15);
      32w32768 &&& 32w65535 : find_first_set_bit_9063044a_0_get_value(16);
      32w65536 &&& 32w131071 : find_first_set_bit_9063044a_0_get_value(17);
      32w131072 &&& 32w262143 : find_first_set_bit_9063044a_0_get_value(18);
      32w262144 &&& 32w524287 : find_first_set_bit_9063044a_0_get_value(19);
      32w524288 &&& 32w1048575 : find_first_set_bit_9063044a_0_get_value(20);
      32w1048576 &&& 32w2097151 : find_first_set_bit_9063044a_0_get_value(21);
      32w2097152 &&& 32w4194303 : find_first_set_bit_9063044a_0_get_value(22);
      32w4194304 &&& 32w8388607 : find_first_set_bit_9063044a_0_get_value(23);
      32w8388608 &&& 32w16777215 : find_first_set_bit_9063044a_0_get_value(24);
      32w16777216 &&& 32w33554431 : find_first_set_bit_9063044a_0_get_value(25);
      32w33554432 &&& 32w67108863 : find_first_set_bit_9063044a_0_get_value(26);
      32w67108864 &&& 32w134217727 : find_first_set_bit_9063044a_0_get_value(27);
      32w134217728 &&& 32w268435455 : find_first_set_bit_9063044a_0_get_value(28);
      32w268435456 &&& 32w536870911 : find_first_set_bit_9063044a_0_get_value(29);
      32w536870912 &&& 32w1073741823 : find_first_set_bit_9063044a_0_get_value(30);
      32w1073741824 &&& 32w2147483647 : find_first_set_bit_9063044a_0_get_value(31);
      32w2147483648 &&& 32w4294967295 : find_first_set_bit_9063044a_0_get_value(32);
    }
  }

  Register<bit<32>,_>(64, 0) vector_register_1249835474944_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1249835474944_0) vector_register_1249835474944_0_read_298 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1249835474944_0_read_298() {
    meta.vector_reg_value0 = vector_register_1249835474944_0_read_298.execute(meta.regexec_vector_register_1249835474944_0_read_298_index0);
  }
  action difference0_compute() {
    meta.difference0 = meta.vector_reg_value0 - meta.find_first_set_bit_9063044a_0_out;
  }
  action min_14_compute() {
    meta.min_14 = min(meta.find_first_set_bit_9063044a_0_out, meta.vector_reg_value0);
  }
  action power_of_two_ff2d99cd_0_get_value(bit<32> v) {
    meta.power_of_two_ff2d99cd_0_out = v;
  }
  table power_of_two_ff2d99cd_0 {
    key = { meta.power_of_two_ff2d99cd_0_key: exact; }
    actions = { power_of_two_ff2d99cd_0_get_value; }
    size = 37;
    default_action = power_of_two_ff2d99cd_0_get_value(0);
    const entries = {
      32w0 : power_of_two_ff2d99cd_0_get_value(1);
      32w1 : power_of_two_ff2d99cd_0_get_value(2);
      32w2 : power_of_two_ff2d99cd_0_get_value(4);
      32w3 : power_of_two_ff2d99cd_0_get_value(8);
      32w4 : power_of_two_ff2d99cd_0_get_value(16);
      32w5 : power_of_two_ff2d99cd_0_get_value(32);
      32w6 : power_of_two_ff2d99cd_0_get_value(64);
      32w7 : power_of_two_ff2d99cd_0_get_value(128);
      32w8 : power_of_two_ff2d99cd_0_get_value(256);
      32w9 : power_of_two_ff2d99cd_0_get_value(512);
      32w10 : power_of_two_ff2d99cd_0_get_value(1024);
      32w11 : power_of_two_ff2d99cd_0_get_value(2048);
      32w12 : power_of_two_ff2d99cd_0_get_value(4096);
      32w13 : power_of_two_ff2d99cd_0_get_value(8192);
      32w14 : power_of_two_ff2d99cd_0_get_value(16384);
      32w15 : power_of_two_ff2d99cd_0_get_value(32768);
      32w16 : power_of_two_ff2d99cd_0_get_value(65536);
      32w17 : power_of_two_ff2d99cd_0_get_value(131072);
      32w18 : power_of_two_ff2d99cd_0_get_value(262144);
      32w19 : power_of_two_ff2d99cd_0_get_value(524288);
      32w20 : power_of_two_ff2d99cd_0_get_value(1048576);
      32w21 : power_of_two_ff2d99cd_0_get_value(2097152);
      32w22 : power_of_two_ff2d99cd_0_get_value(4194304);
      32w23 : power_of_two_ff2d99cd_0_get_value(8388608);
      32w24 : power_of_two_ff2d99cd_0_get_value(16777216);
      32w25 : power_of_two_ff2d99cd_0_get_value(33554432);
      32w26 : power_of_two_ff2d99cd_0_get_value(67108864);
      32w27 : power_of_two_ff2d99cd_0_get_value(134217728);
      32w28 : power_of_two_ff2d99cd_0_get_value(268435456);
      32w29 : power_of_two_ff2d99cd_0_get_value(536870912);
      32w30 : power_of_two_ff2d99cd_0_get_value(1073741824);
      32w31 : power_of_two_ff2d99cd_0_get_value(2147483648);
    }
  }

  action power_of_two_ff2d99cd_1_get_value(bit<32> v) {
    meta.power_of_two_ff2d99cd_1_out = v;
  }
  table power_of_two_ff2d99cd_1 {
    key = { meta.power_of_two_ff2d99cd_1_key: exact; }
    actions = { power_of_two_ff2d99cd_1_get_value; }
    size = 37;
    default_action = power_of_two_ff2d99cd_1_get_value(0);
    const entries = {
      32w0 : power_of_two_ff2d99cd_1_get_value(1);
      32w1 : power_of_two_ff2d99cd_1_get_value(2);
      32w2 : power_of_two_ff2d99cd_1_get_value(4);
      32w3 : power_of_two_ff2d99cd_1_get_value(8);
      32w4 : power_of_two_ff2d99cd_1_get_value(16);
      32w5 : power_of_two_ff2d99cd_1_get_value(32);
      32w6 : power_of_two_ff2d99cd_1_get_value(64);
      32w7 : power_of_two_ff2d99cd_1_get_value(128);
      32w8 : power_of_two_ff2d99cd_1_get_value(256);
      32w9 : power_of_two_ff2d99cd_1_get_value(512);
      32w10 : power_of_two_ff2d99cd_1_get_value(1024);
      32w11 : power_of_two_ff2d99cd_1_get_value(2048);
      32w12 : power_of_two_ff2d99cd_1_get_value(4096);
      32w13 : power_of_two_ff2d99cd_1_get_value(8192);
      32w14 : power_of_two_ff2d99cd_1_get_value(16384);
      32w15 : power_of_two_ff2d99cd_1_get_value(32768);
      32w16 : power_of_two_ff2d99cd_1_get_value(65536);
      32w17 : power_of_two_ff2d99cd_1_get_value(131072);
      32w18 : power_of_two_ff2d99cd_1_get_value(262144);
      32w19 : power_of_two_ff2d99cd_1_get_value(524288);
      32w20 : power_of_two_ff2d99cd_1_get_value(1048576);
      32w21 : power_of_two_ff2d99cd_1_get_value(2097152);
      32w22 : power_of_two_ff2d99cd_1_get_value(4194304);
      32w23 : power_of_two_ff2d99cd_1_get_value(8388608);
      32w24 : power_of_two_ff2d99cd_1_get_value(16777216);
      32w25 : power_of_two_ff2d99cd_1_get_value(33554432);
      32w26 : power_of_two_ff2d99cd_1_get_value(67108864);
      32w27 : power_of_two_ff2d99cd_1_get_value(134217728);
      32w28 : power_of_two_ff2d99cd_1_get_value(268435456);
      32w29 : power_of_two_ff2d99cd_1_get_value(536870912);
      32w30 : power_of_two_ff2d99cd_1_get_value(1073741824);
      32w31 : power_of_two_ff2d99cd_1_get_value(2147483648);
    }
  }

  action compute_op_sub_85() {
    meta.op_sub_85_out = meta.power_of_two_ff2d99cd_0_out - meta.power_of_two_ff2d99cd_1_out;
  }

  Register<bit<32>,_>(1, 0) vector_register_1247687987200_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_read_and_add = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
      value = value + meta.vector_register_1247687987200_0_operand;
    }
  };


  action compute_op_add_86() {
    meta.op_add_86_out = meta.vector_reg_value1 + meta.op_sub_85_out;
  }

  MathUnit<bit<32>>(MathOp_t.DIV, 3046596202) divide_19_mu;
  Register<bit<32>,_>(1, 0) divide_19;
  RegisterAction<bit<32>, bit<8>, bit<32>>(divide_19) divide_19_calc = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = divide_19_mu.execute(meta.divide_19_denom);
      out_value = value;
    }
  };

  Register<bit<32>,_>(1, 0) vector_register_1251982962688_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1251982962688_0) vector_register_1251982962688_0_read_2207 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action ln_5c875c9c_0_get_value(bit<32> v) {
    meta.ln_5c875c9c_0_out = v;
  }
  table ln_5c875c9c_0 {
    key = { meta.ln_5c875c9c_0_key: exact; }
    actions = { ln_5c875c9c_0_get_value; }
    size = 73;
    default_action = ln_5c875c9c_0_get_value(0);
    const entries = {
      32w1 : ln_5c875c9c_0_get_value(0);
      32w2 : ln_5c875c9c_0_get_value(44);
      32w3 : ln_5c875c9c_0_get_value(70);
      32w4 : ln_5c875c9c_0_get_value(88);
      32w5 : ln_5c875c9c_0_get_value(103);
      32w6 : ln_5c875c9c_0_get_value(114);
      32w7 : ln_5c875c9c_0_get_value(124);
      32w8 : ln_5c875c9c_0_get_value(133);
      32w9 : ln_5c875c9c_0_get_value(140);
      32w10 : ln_5c875c9c_0_get_value(147);
      32w11 : ln_5c875c9c_0_get_value(153);
      32w12 : ln_5c875c9c_0_get_value(159);
      32w13 : ln_5c875c9c_0_get_value(164);
      32w14 : ln_5c875c9c_0_get_value(168);
      32w15 : ln_5c875c9c_0_get_value(173);
      32w16 : ln_5c875c9c_0_get_value(177);
      32w17 : ln_5c875c9c_0_get_value(181);
      32w18 : ln_5c875c9c_0_get_value(184);
      32w19 : ln_5c875c9c_0_get_value(188);
      32w20 : ln_5c875c9c_0_get_value(191);
      32w21 : ln_5c875c9c_0_get_value(194);
      32w22 : ln_5c875c9c_0_get_value(197);
      32w23 : ln_5c875c9c_0_get_value(200);
      32w24 : ln_5c875c9c_0_get_value(203);
      32w25 : ln_5c875c9c_0_get_value(206);
      32w26 : ln_5c875c9c_0_get_value(208);
      32w27 : ln_5c875c9c_0_get_value(210);
      32w28 : ln_5c875c9c_0_get_value(213);
      32w29 : ln_5c875c9c_0_get_value(215);
      32w30 : ln_5c875c9c_0_get_value(217);
      32w31 : ln_5c875c9c_0_get_value(219);
      32w32 : ln_5c875c9c_0_get_value(221);
      32w33 : ln_5c875c9c_0_get_value(223);
      32w34 : ln_5c875c9c_0_get_value(225);
      32w35 : ln_5c875c9c_0_get_value(227);
      32w36 : ln_5c875c9c_0_get_value(229);
      32w37 : ln_5c875c9c_0_get_value(231);
      32w38 : ln_5c875c9c_0_get_value(232);
      32w39 : ln_5c875c9c_0_get_value(234);
      32w40 : ln_5c875c9c_0_get_value(236);
      32w41 : ln_5c875c9c_0_get_value(237);
      32w42 : ln_5c875c9c_0_get_value(239);
      32w43 : ln_5c875c9c_0_get_value(240);
      32w44 : ln_5c875c9c_0_get_value(242);
      32w45 : ln_5c875c9c_0_get_value(243);
      32w46 : ln_5c875c9c_0_get_value(245);
      32w47 : ln_5c875c9c_0_get_value(246);
      32w48 : ln_5c875c9c_0_get_value(247);
      32w49 : ln_5c875c9c_0_get_value(249);
      32w50 : ln_5c875c9c_0_get_value(250);
      32w51 : ln_5c875c9c_0_get_value(251);
      32w52 : ln_5c875c9c_0_get_value(252);
      32w53 : ln_5c875c9c_0_get_value(254);
      32w54 : ln_5c875c9c_0_get_value(255);
      32w55 : ln_5c875c9c_0_get_value(256);
      32w56 : ln_5c875c9c_0_get_value(257);
      32w57 : ln_5c875c9c_0_get_value(258);
      32w58 : ln_5c875c9c_0_get_value(259);
      32w59 : ln_5c875c9c_0_get_value(260);
      32w60 : ln_5c875c9c_0_get_value(262);
      32w61 : ln_5c875c9c_0_get_value(263);
      32w62 : ln_5c875c9c_0_get_value(264);
      32w63 : ln_5c875c9c_0_get_value(265);
      32w64 : ln_5c875c9c_0_get_value(266);
    }
  }


  apply {
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data0[15:0] + 14;
    }
    meta.to_egress = 0;

    ingress_port_to_nf_dev.apply();
    hdr.cpu.time = meta.time;

    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

    } else {
      // EP node  0:Ignore
      // BDD node 3:vector_periodic_clear
      // EP node  5:Ignore
      // BDD node 4:vector_periodic_clear
      // EP node  12:Ignore
      // BDD node 5:vector_periodic_clear
      // EP node  22:ParserExtraction
      // BDD node 6:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  39:ParserCondition
        // BDD node 7:if
        if (meta.pc_7 == 1) {
          // EP node  40:Then
          // BDD node 7:if
          // EP node  56:ParserExtraction
          // BDD node 8:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  82:HashObj
            // BDD node 9:hash_obj
            hash_9_calc();
            bit<32> hll_hash0 = hash_9_value;
            // EP node  148:FindFirstSetBit
            // BDD node 10:find_first_set_bit
            meta.find_first_set_bit_9063044a_0_key = (hll_hash0) & (32w0x000fffff);
            find_first_set_bit_9063044a_0.apply();
            // EP node  298:VectorRegisterLookup
            // BDD node 11:vector_borrow
            meta.regexec_vector_register_1249835474944_0_read_298_index0 = (hll_hash0) >> (32w0x0000001a);
            regexec_vector_register_1249835474944_0_read_298();
            // EP node  368:If
            // BDD node 12:if
            difference0_compute();
            if (!((((meta.vector_reg_value0)[31:31] == 0 && (meta.find_first_set_bit_9063044a_0_out)[31:31] == 1) || ((meta.vector_reg_value0)[31:31] == 0 && (meta.find_first_set_bit_9063044a_0_out)[31:31] == 0 && meta.difference0[31:31] == 1) || ((meta.vector_reg_value0)[31:31] == 1 && (meta.find_first_set_bit_9063044a_0_out)[31:31] == 1 && meta.difference0[31:31] == 1)))){
              // EP node  369:Then
              // BDD node 12:if
              // EP node  513:Ignore
              // BDD node 13:vector_return
              // EP node  625:MinMax
              // BDD node 14:min
              min_14_compute();
              // EP node  777:PowerOfTwo
              // BDD node 15:power_of_two
              meta.power_of_two_ff2d99cd_0_key = (32w0x00000014) - (meta.min_14);
              power_of_two_ff2d99cd_0.apply();
              // EP node  937:PowerOfTwo
              // BDD node 16:power_of_two
              meta.power_of_two_ff2d99cd_1_key = (32w0x00000014) - (meta.find_first_set_bit_9063044a_0_out);
              power_of_two_ff2d99cd_1.apply();
              // EP node  1106:Ignore
              // BDD node 17:vector_borrow
              // EP node  1322:ArithmeticOp
              // BDD node 85:op_sub
              compute_op_sub_85();
              // EP node  1490:VectorRegisterModify
              // BDD node 18:vector_return
              meta.vector_register_1247687987200_0_operand = meta.op_sub_85_out;
              meta.vector_reg_value1 = vector_register_1247687987200_0_read_and_add.execute(32w0x00000000);
              // EP node  1686:ArithmeticOp
              // BDD node 86:op_add
              compute_op_add_86();
              // EP node  1848:Divide
              // BDD node 19:divide
              meta.divide_19_denom = (32w0x04000000) - (meta.op_add_86_out);
              bit<32> quotient0 = divide_19_calc.execute(0);
              // EP node  2207:VectorRegisterLookup
              // BDD node 20:vector_borrow
              meta.vector_reg_value2 = vector_register_1251982962688_0_read_2207.execute(32w0x00000000);
              // EP node  2456:If
              // BDD node 21:if
              if ((32w0x00000000) != (meta.min_14)){
                // EP node  2457:Then
                // BDD node 21:if
                // EP node  2574:Ignore
                // BDD node 22:vector_return
                // EP node  2754:If
                // BDD node 23:if
                meta.cond0 = false;
                if ((24w0x000000) == (quotient0[31:8])){
                  if ((quotient0[7:0]) < (8w0xa0)){
                    meta.cond0 = true;
                  }
                }
                if (meta.cond0) {
                  // EP node  2755:Then
                  // BDD node 23:if
                  // EP node  3795:If
                  // BDD node 24:if
                  if ((meta.vector_reg_value2) <= (32w0x0000003f)){
                    // EP node  3796:Then
                    // BDD node 24:if
                    // EP node  3923:Ln
                    // BDD node 25:ln
                    meta.ln_5c875c9c_0_key = (32w0x00000040) - (meta.vector_reg_value2);
                    ln_5c875c9c_0.apply();
                    // EP node  4322:SendToEgress
                    // BDD node 26:packet_return_chunk
                    meta.to_egress = 1;
                    hdr.recirc.setValid();
                    hdr.egress_state.setValid();
                    hdr.egress_state.code_path = 0;
                    hdr.egress_state.time = meta.time;
                    hdr.egress_state.e32_0 = meta.dev;
                    hdr.egress_state.e32_1 = meta.ln_5c875c9c_0_out;
                    nf_dev[15:0] = hdr.egress_state.e32_0[15:0];
                  } else {
                    // EP node  3797:Else
                    // BDD node 24:if
                    // EP node  5752:SendToEgress
                    // BDD node 29:packet_return_chunk
                    meta.to_egress = 1;
                    hdr.recirc.setValid();
                    hdr.egress_state.setValid();
                    hdr.egress_state.code_path = 1;
                    hdr.egress_state.time = meta.time;
                    hdr.egress_state.e32_0 = meta.dev;
                    hdr.egress_state.e32_1 = quotient0;
                    nf_dev[15:0] = hdr.egress_state.e32_0[15:0];
                  }
                } else {
                  // EP node  2756:Else
                  // BDD node 23:if
                  // EP node  3045:SendToEgress
                  // BDD node 32:packet_return_chunk
                  meta.to_egress = 1;
                  hdr.recirc.setValid();
                  hdr.egress_state.setValid();
                  hdr.egress_state.code_path = 2;
                  hdr.egress_state.time = meta.time;
                  hdr.egress_state.e32_0 = meta.dev;
                  hdr.egress_state.e32_1 = quotient0;
                  nf_dev[15:0] = hdr.egress_state.e32_0[15:0];
                }
              } else {
                // EP node  2458:Else
                // BDD node 21:if
                // EP node  5628:SendToController
                // BDD node 35:vector_return
                fwd_op = fwd_op_t.FORWARD_TO_CPU;
                build_cpu_hdr(1);
                hdr.cpu.find_first_set_bit_9063044a_0_out = meta.find_first_set_bit_9063044a_0_out;
                hdr.cpu.vector_reg_value0 = meta.vector_reg_value0;
                hdr.cpu.dev = meta.dev;
                hdr.cpu.min_14 = meta.min_14;
                hdr.cpu.quotient0 = quotient0;
                hdr.cpu.vector_reg_value2 = meta.vector_reg_value2;
              }
            } else {
              // EP node  370:Else
              // BDD node 12:if
              // EP node  5318:SendToController
              // BDD node 48:vector_return
              fwd_op = fwd_op_t.FORWARD_TO_CPU;
              build_cpu_hdr(0);
              hdr.cpu.vector_reg_value0 = meta.vector_reg_value0;
              hdr.cpu.find_first_set_bit_9063044a_0_out = meta.find_first_set_bit_9063044a_0_out;
              hdr.cpu.hll_hash0 = hll_hash0;
              hdr.cpu.dev = meta.dev;
            }
          }
        } else {
          // EP node  41:Else
          // BDD node 7:if
          // EP node  6019:ParserReject
          // BDD node 84:DROP
        }
      }

    }

    forwarding_tbl.apply();
    if (meta.leaving != 0 && meta.to_egress == 0) {
      hdr.recirc.setInvalid();
      hdr.egress_state.setInvalid();
    }
    if (meta.leaving == 0) {
      hdr.cpu.setInvalid();
    }

    if (meta.to_egress == 1) {
      ig_tm_md.bypass_egress = 0;
    } else {
      ig_tm_md.bypass_egress = 1;
    }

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
    pkt.extract(hdr.recirc);
    pkt.extract(hdr.egress_state);
    pkt.extract(hdr.hdr0);
    pkt.extract(hdr.hdr1);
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


  action hdr_val0_calc() { eg_md.hdr_val0 = (32w0x0000010a) - (hdr.egress_state.e32_1); }

  action rewrite_27() {
  }
  action rewrite_30() {
  }
  action rewrite_33() {
  }

  apply {
    if (hdr.egress_state.code_path == 0) {
      // EP node  4576:ModifyHeader
      // BDD node 27:packet_return_chunk
      hdr_val0_calc();
      rewrite_27();
      @in_hash { hdr.hdr0.data3 = eg_md.hdr_val0[23:16] ++ eg_md.hdr_val0[31:24] ++ 8w0x00 ++ 8w0x00; }
      @in_hash { hdr.hdr0.data2 = eg_md.hdr_val0[7:0] ++ eg_md.hdr_val0[15:8]; }
      // EP node  4858:Forward
      // BDD node 28:FORWARD
      hdr.recirc.setInvalid();
      hdr.egress_state.setInvalid();
    } else if (hdr.egress_state.code_path == 1) {
      // EP node  6274:ModifyHeader
      // BDD node 30:packet_return_chunk
      rewrite_30();
      @in_hash { hdr.hdr0.data3 = hdr.egress_state.e32_1[23:16] ++ hdr.egress_state.e32_1[31:24] ++ 8w0x00 ++ 8w0x00; }
      @in_hash { hdr.hdr0.data2 = hdr.egress_state.e32_1[7:0] ++ hdr.egress_state.e32_1[15:8]; }
      // EP node  6468:Forward
      // BDD node 31:FORWARD
      hdr.recirc.setInvalid();
      hdr.egress_state.setInvalid();
    } else if (hdr.egress_state.code_path == 2) {
      // EP node  3253:ModifyHeader
      // BDD node 33:packet_return_chunk
      rewrite_33();
      @in_hash { hdr.hdr0.data3 = hdr.egress_state.e32_1[23:16] ++ hdr.egress_state.e32_1[31:24] ++ 8w0x00 ++ 8w0x00; }
      @in_hash { hdr.hdr0.data2 = hdr.egress_state.e32_1[7:0] ++ hdr.egress_state.e32_1[15:8]; }
      // EP node  3486:Forward
      // BDD node 34:FORWARD
      hdr.recirc.setInvalid();
      hdr.egress_state.setInvalid();
    }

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
