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
  bit<32> bf_1248761733120_estimate;
  bit<32> vector_reg_value0;
  bit<32> dev;
  bit<32> cached_insert_success0;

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
  bit<8> vector_register_1251982962688_0_op;
  bit<16> vector_register_1251982962688_0_index;
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<32> key_32b_0;
  bit<32> fcfs_ct_1249835474944_key_32b_0;
  bit<32> punt_deadline; // meta.time minus the punt gate's window
  bool hit0;
  bit<32> vector_reg_value0;
  bit<32> regexec_vector_register_1251982962688_0_read_1675_index0;
  bit<32> bf_1248761733120_estimate;
  bit<8> bf_1248761733120_row_hits;
  bit<32> reg_write0;
  bit<32> regexec_vector_register_1251982962688_0_write_3531_index0;
  bit<16> pkt_len;
  bit<1> pc_138;
  bit<1> pc_140;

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
    meta.pc_138 = 0;
    meta.pc_140 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_138;
  }
  state parser_138 {
    transition parser_138_0;
  }
  state parser_138_0 {
    transition select (hdr.hdr0.data3) {
      16w0x0800: parser_139;
      default: parser_202;
    }
  }
  state parser_139 {
    meta.pc_138 = 1;
    pkt.extract(hdr.hdr1);
    transition parser_140;
  }
  state parser_202 {
    transition reject;
  }
  state parser_140 {
    transition parser_140_0;
  }
  state parser_140_0 {
    transition select (hdr.hdr1.data2[23:16]) {
      8w0x06: parser_141;
      8w0x11: parser_141;
      default: parser_200;
    }
  }
  state parser_141 {
    meta.pc_140 = 1;
    pkt.extract(hdr.hdr2);
    transition parser_197;
  }
  state parser_200 {
    transition reject;
  }
  state parser_197 {
    transition accept;
  }

}


@pa_no_overlay("ingress", "meta.regexec_vector_register_1251982962688_0_read_1675_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1251982962688_0_write_3531_index0")
@pa_solitary("ingress", "meta.pc_138")
@pa_solitary("ingress", "meta.pc_140")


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

  bit<32> vector_table_1246614245376_142_get_value_param0 = 32w0;
  action vector_table_1246614245376_142_get_value(bit<32> _vector_table_1246614245376_142_get_value_param0) {
    vector_table_1246614245376_142_get_value_param0 = _vector_table_1246614245376_142_get_value_param0;
  }

  table vector_table_1246614245376_142 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1246614245376_142_get_value;
    }
    size = 36;
  }

  Hash<bit<14>>(HashAlgorithm_t.CRC32) fcfs_ct_1249835474944_hash_145;
  Register<bit<32>,_>(65536, 0) fcfs_ct_1249835474944_reg_liveness;
  RegisterAction<bit<32>, bit<32>, bool>(fcfs_ct_1249835474944_reg_liveness) fcfs_ct_1249835474944_reg_liveness_query_timestamp = {
    void apply(inout bit<32> alarm, out bool was_alive) {
      if (meta.time > alarm) {
        was_alive = false;
      } else {
        was_alive = true;
      }
    }
  };

  RegisterAction<bit<32>, bit<32>, bool>(fcfs_ct_1249835474944_reg_liveness) fcfs_ct_1249835474944_reg_liveness_query_and_refresh_timestamp = {
    void apply(inout bit<32> alarm, out bool was_alive) {
      if (meta.time > alarm) {
        was_alive = false;
      } else {
        was_alive = true;
      }
      alarm = meta.time + 16384;
    }
  };

  Register<bit<32>,_>(16384, 0) fcfs_ct_1249835474944_reg_key_0;
  RegisterAction<bit<32>, bit<14>, void>(fcfs_ct_1249835474944_reg_key_0) fcfs_ct_1249835474944_reg_key_0_write = {
    void apply(inout bit<32> value) {
      value = meta.fcfs_ct_1249835474944_key_32b_0;
    }
  };

  RegisterAction<bit<32>, bit<14>, bit<8>>(fcfs_ct_1249835474944_reg_key_0) fcfs_ct_1249835474944_reg_key_0_check_value = {
    void apply(inout bit<32> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_ct_1249835474944_key_32b_0) {
        match = 1;
      } else {
        match = 0;
      }
    }
  };

  Register<bit<32>,_>(16384, 0) fcfs_ct_1249835474944_reg_punt_gate;
  RegisterAction<bit<32>, bit<14>, bool>(fcfs_ct_1249835474944_reg_punt_gate) fcfs_ct_1249835474944_reg_punt_gate_claim_if_stale = {
    void apply(inout bit<32> stamp, out bool claimed) {
      if (stamp < meta.punt_deadline) {
        claimed = true;
        stamp = meta.time;
      } else {
        claimed = false;
      }
    }
  };

  bit<32> fcfs_ct_1249835474944_table_145_get_value_param0 = 32w0;
  action fcfs_ct_1249835474944_table_145_get_value(bit<32> _fcfs_ct_1249835474944_table_145_get_value_param0) {
    fcfs_ct_1249835474944_table_145_get_value_param0 = _fcfs_ct_1249835474944_table_145_get_value_param0;
  }

  table fcfs_ct_1249835474944_table_145 {
    key = {
      meta.fcfs_ct_1249835474944_key_32b_0: exact;
    }
    actions = {
      fcfs_ct_1249835474944_table_145_get_value;
    }
    size = 72818;
    idle_timeout = true;
  }

  bit<14> fcfs_ct_1249835474944_hash_145_value;
  action fcfs_ct_1249835474944_hash_145_calc() {
    fcfs_ct_1249835474944_hash_145_value = fcfs_ct_1249835474944_hash_145.get({
      meta.fcfs_ct_1249835474944_key_32b_0
      });
      fcfs_ct_1249835474944_table_145_get_value_param0[13:0] = fcfs_ct_1249835474944_hash_145_value;
  }
  bool punt_allowed0 = true;
  bit<8> match_counter0 = 0;
  action fcfs_ct_1249835474944_check_key_0_145() {
    match_counter0 = match_counter0 + fcfs_ct_1249835474944_reg_key_0_check_value.execute(fcfs_ct_1249835474944_hash_145_value);
  }
  action punt_gate_8730() {
    punt_allowed0 = fcfs_ct_1249835474944_reg_punt_gate_claim_if_stale.execute(fcfs_ct_1249835474944_hash_145_value);
  }
  Register<bit<32>,_>(65536, 0) vector_register_1251982962688_0;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1251982962688_0) vector_register_1251982962688_0_read_1675 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1251982962688_0_read_1675() {
    meta.vector_reg_value0 = vector_register_1251982962688_0_read_1675.execute((bit<32>)meta.vector_register_1251982962688_0_index);
  }
  Register<bit<1>,_>(1024, 0) bf_1248761733120_row_0;
  Register<bit<1>,_>(1024, 0) bf_1248761733120_row_1;
  Register<bit<1>,_>(1024, 0) bf_1248761733120_row_2;
  Register<bit<1>,_>(1024, 0) bf_1248761733120_row_3;

  action bf_1248761733120_all_rows_hit() {
    meta.bf_1248761733120_estimate = 1;
  }

  Hash<bit<10>>(HashAlgorithm_t.CRC32) bf_1248761733120_hash_0_1775;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1248761733120_hash_1_1775_poly; // p1
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, bf_1248761733120_hash_1_1775_poly) bf_1248761733120_hash_1_1775;
  CRCPolynomial<bit<32>>(32w0x99f29aad, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1248761733120_hash_2_1775_poly; // p2
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, bf_1248761733120_hash_2_1775_poly) bf_1248761733120_hash_2_1775;
  CRCPolynomial<bit<32>>(32w0x21bca2c3, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1248761733120_hash_3_1775_poly; // p3
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, bf_1248761733120_hash_3_1775_poly) bf_1248761733120_hash_3_1775;

  RegisterAction<bit<1>, bit<10>, bit<1>>(bf_1248761733120_row_0) bf_1248761733120_row_0_read_and_set = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
      value = 1;
    }
  };

  bit<1> bf_1248761733120_row_0_read_and_set_value;
  action bf_1248761733120_row_0_read_and_set_execute() {
    bf_1248761733120_row_0_read_and_set_value = bf_1248761733120_row_0_read_and_set.execute(bf_1248761733120_hash_0_1775.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1248761733120_row_hits[0:0] = bf_1248761733120_row_0_read_and_set_value[0:0];
  }

  RegisterAction<bit<1>, bit<10>, bit<1>>(bf_1248761733120_row_1) bf_1248761733120_row_1_read_and_set = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
      value = 1;
    }
  };

  bit<1> bf_1248761733120_row_1_read_and_set_value;
  action bf_1248761733120_row_1_read_and_set_execute() {
    bf_1248761733120_row_1_read_and_set_value = bf_1248761733120_row_1_read_and_set.execute(bf_1248761733120_hash_1_1775.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1248761733120_row_hits[1:1] = bf_1248761733120_row_1_read_and_set_value[0:0];
  }

  RegisterAction<bit<1>, bit<10>, bit<1>>(bf_1248761733120_row_2) bf_1248761733120_row_2_read_and_set = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
      value = 1;
    }
  };

  bit<1> bf_1248761733120_row_2_read_and_set_value;
  action bf_1248761733120_row_2_read_and_set_execute() {
    bf_1248761733120_row_2_read_and_set_value = bf_1248761733120_row_2_read_and_set.execute(bf_1248761733120_hash_2_1775.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1248761733120_row_hits[2:2] = bf_1248761733120_row_2_read_and_set_value[0:0];
  }

  RegisterAction<bit<1>, bit<10>, bit<1>>(bf_1248761733120_row_3) bf_1248761733120_row_3_read_and_set = {
    void apply(inout bit<1> value, out bit<1> out_value) {
      out_value = value;
      value = 1;
    }
  };

  bit<1> bf_1248761733120_row_3_read_and_set_value;
  action bf_1248761733120_row_3_read_and_set_execute() {
    bf_1248761733120_row_3_read_and_set_value = bf_1248761733120_row_3_read_and_set.execute(bf_1248761733120_hash_3_1775.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
    meta.bf_1248761733120_row_hits[3:3] = bf_1248761733120_row_3_read_and_set_value[0:0];
  }

  bit<16> vector_table_1253056708608_186_get_value_param0 = 16w0;
  action vector_table_1253056708608_186_get_value(bit<16> _vector_table_1253056708608_186_get_value_param0) {
    vector_table_1253056708608_186_get_value_param0 = _vector_table_1253056708608_186_get_value_param0;
  }

  table vector_table_1253056708608_186 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1253056708608_186_get_value;
    }
    size = 36;
  }


  RegisterAction<bit<32>, bit<32>, void>(vector_register_1251982962688_0) vector_register_1251982962688_0_write_3531 = {
    void apply(inout bit<32> value) {
      value = meta.reg_write0;
    }
  };

  action regexec_vector_register_1251982962688_0_write_3531() {
    vector_register_1251982962688_0_write_3531.execute((bit<32>)meta.vector_register_1251982962688_0_index);
  }
  Hash<bit<10>>(HashAlgorithm_t.CRC32) bf_1248761733120_hash_0_3773;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1248761733120_hash_1_3773_poly; // p1
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, bf_1248761733120_hash_1_3773_poly) bf_1248761733120_hash_1_3773;
  CRCPolynomial<bit<32>>(32w0x99f29aad, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1248761733120_hash_2_3773_poly; // p2
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, bf_1248761733120_hash_2_3773_poly) bf_1248761733120_hash_2_3773;
  CRCPolynomial<bit<32>>(32w0x21bca2c3, true, false, false, 32w0xffffffff, 32w0xffffffff) bf_1248761733120_hash_3_3773_poly; // p3
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, bf_1248761733120_hash_3_3773_poly) bf_1248761733120_hash_3_3773;

  RegisterAction<bit<1>, bit<10>, void>(bf_1248761733120_row_0) bf_1248761733120_row_0_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1248761733120_row_0_set_to_one_execute() {
    bf_1248761733120_row_0_set_to_one.execute(bf_1248761733120_hash_0_3773.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
  }

  RegisterAction<bit<1>, bit<10>, void>(bf_1248761733120_row_1) bf_1248761733120_row_1_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1248761733120_row_1_set_to_one_execute() {
    bf_1248761733120_row_1_set_to_one.execute(bf_1248761733120_hash_1_3773.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
  }

  RegisterAction<bit<1>, bit<10>, void>(bf_1248761733120_row_2) bf_1248761733120_row_2_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1248761733120_row_2_set_to_one_execute() {
    bf_1248761733120_row_2_set_to_one.execute(bf_1248761733120_hash_2_3773.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
  }

  RegisterAction<bit<1>, bit<10>, void>(bf_1248761733120_row_3) bf_1248761733120_row_3_set_to_one = {
    void apply(inout bit<1> value) {
      value = 1;
    }
  };

  action bf_1248761733120_row_3_set_to_one_execute() {
    bf_1248761733120_row_3_set_to_one.execute(bf_1248761733120_hash_3_3773.get({
      hdr.hdr1.data3,
      hdr.hdr2.data0[15:0]
    }));
  }

  bit<16> vector_table_1253056708608_161_get_value_param0 = 16w0;
  action vector_table_1253056708608_161_get_value(bit<16> _vector_table_1253056708608_161_get_value_param0) {
    vector_table_1253056708608_161_get_value_param0 = _vector_table_1253056708608_161_get_value_param0;
  }

  table vector_table_1253056708608_161 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1253056708608_161_get_value;
    }
    size = 36;
  }

  bit<16> vector_table_1253056708608_192_get_value_param0 = 16w0;
  action vector_table_1253056708608_192_get_value(bit<16> _vector_table_1253056708608_192_get_value_param0) {
    vector_table_1253056708608_192_get_value_param0 = _vector_table_1253056708608_192_get_value_param0;
  }

  table vector_table_1253056708608_192 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1253056708608_192_get_value;
    }
    size = 36;
  }


  table vector_register_1251982962688_0_tbl {
    key = { meta.vector_register_1251982962688_0_op: exact; }
    actions = { regexec_vector_register_1251982962688_0_read_1675; regexec_vector_register_1251982962688_0_write_3531; NoAction; }
    const entries = {
      1 : regexec_vector_register_1251982962688_0_read_1675();
      2 : regexec_vector_register_1251982962688_0_write_3531();
    }
    default_action = NoAction();
    size = 2;
  }
  apply {
    meta.punt_deadline = meta.time - 128;
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data0[15:0] + 14;
    }

    ingress_port_to_nf_dev.apply();


    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

    } else {

      // EP node  0:Ignore
      // BDD node 135:expire_items_single_map
      // EP node  4:Ignore
      // BDD node 136:bf_periodic_cleanup
      // EP node  11:ParserExtraction
      // BDD node 137:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  24:ParserCondition
        // BDD node 138:if
        if (meta.pc_138 == 1) {
          // EP node  25:Then
          // BDD node 138:if
          // EP node  39:ParserExtraction
          // BDD node 139:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  76:ParserCondition
            // BDD node 140:if
            if (meta.pc_140 == 1) {
              // EP node  77:Then
              // BDD node 140:if
              // EP node  120:ParserExtraction
              // BDD node 141:packet_borrow_next_chunk
              if(hdr.hdr2.isValid()) {
                // EP node  191:VectorTableLookup
                // BDD node 142:vector_borrow
                meta.key_32b_0 = meta.dev;
                vector_table_1246614245376_142.apply();
                // EP node  243:Ignore
                // BDD node 143:vector_return
                // EP node  312:If
                // BDD node 144:if
                if ((32w0x00000000) == (vector_table_1246614245376_142_get_value_param0)){
                  // EP node  313:Then
                  // BDD node 144:if
                  // EP node  873:FCFSCachedTableReadInsert
                  // BDD node 145:map_get
                  meta.fcfs_ct_1249835474944_key_32b_0 = hdr.hdr1.data3;
                  meta.hit0 = fcfs_ct_1249835474944_table_145.apply().hit;
                  bit<32> cached_insert_success0 = 0;
                  if (!meta.hit0) {
                    fcfs_ct_1249835474944_hash_145_calc();
                    bool fcfs_ct_is_alive0 = fcfs_ct_1249835474944_reg_liveness_query_and_refresh_timestamp.execute(fcfs_ct_1249835474944_table_145_get_value_param0);
                    if (fcfs_ct_is_alive0) {
                      fcfs_ct_1249835474944_check_key_0_145();
                      if (match_counter0 == 1) {
                        meta.hit0 = true;
                      }
                      else {
                        punt_gate_8730();
                      }
                    } else {
                      fcfs_ct_1249835474944_reg_key_0_write.execute(fcfs_ct_1249835474944_hash_145_value);
                      cached_insert_success0 = 1;
                    }
                  }
                  // EP node  874:If
                  // BDD node 145:map_get
                  if (meta.hit0){
                    // EP node  875:Then
                    // BDD node 145:map_get
                    // EP node  1526:Ignore
                    // BDD node 167:dchain_rejuvenate_index
                    // EP node  1675:VectorRegisterLookup
                    // BDD node 168:vector_borrow
                    meta.regexec_vector_register_1251982962688_0_read_1675_index0 = fcfs_ct_1249835474944_table_145_get_value_param0;
                    meta.bf_1248761733120_estimate = 0;
                    meta.bf_1248761733120_row_hits = 0;
                    meta.vector_register_1251982962688_0_index = (bit<16>)(meta.regexec_vector_register_1251982962688_0_read_1675_index0);
                    meta.vector_register_1251982962688_0_op = 1;
                    // EP node  1775:BloomFilterQueryAndSet
                    // BDD node 169:bf_query
                    bf_1248761733120_row_0_read_and_set_execute();
                    bf_1248761733120_row_1_read_and_set_execute();
                    bf_1248761733120_row_2_read_and_set_execute();
                    bf_1248761733120_row_3_read_and_set_execute();
                    if (meta.bf_1248761733120_row_hits == 8w0x0f) {
                      bf_1248761733120_all_rows_hit();
                    }
                    vector_register_1251982962688_0_tbl.apply();
                    // EP node  1905:If
                    // BDD node 171:if
                    if ((32w0x00000000) == (meta.bf_1248761733120_estimate)){
                      // EP node  1906:Then
                      // BDD node 171:if
                      // EP node  5544:If
                      // BDD node 172:if
                      if ((meta.vector_reg_value0) <= (32w0x0000000f)){
                        // EP node  5545:Then
                        // BDD node 172:if
                        // EP node  6163:SendToController
                        // BDD node 173:vector_return
                        if (punt_allowed0) {
                          fwd_op = fwd_op_t.FORWARD_TO_CPU;
                          build_cpu_hdr(1);
                          hdr.cpu.time = meta.time;
                          hdr.cpu.bf_1248761733120_estimate = meta.bf_1248761733120_estimate;
                          hdr.cpu.vector_reg_value0 = meta.vector_reg_value0;
                          hdr.cpu.dev = meta.dev;
                        } else {
                          fwd_op = fwd_op_t.DROP;
                        }
                      } else {
                        // EP node  5546:Else
                        // BDD node 172:if
                        // EP node  6338:Ignore
                        // BDD node 180:vector_return
                        // EP node  7747:Drop
                        // BDD node 184:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    } else {
                      // EP node  1907:Else
                      // BDD node 171:if
                      // EP node  2016:Ignore
                      // BDD node 185:vector_return
                      // EP node  2133:VectorTableLookup
                      // BDD node 186:vector_borrow
                      meta.key_32b_0 = meta.dev;
                      vector_table_1253056708608_186.apply();
                      // EP node  2288:Ignore
                      // BDD node 187:vector_return
                      // EP node  2818:Forward
                      // BDD node 191:FORWARD
                      nf_dev[15:0] = vector_table_1253056708608_186_get_value_param0;
                    }
                  } else {
                    // EP node  876:Else
                    // BDD node 145:map_get
                    // EP node  877:If
                    // BDD node 145:map_get
                    if ((cached_insert_success0) != (32w0x00000000)){
                      // EP node  878:Then
                      // BDD node 145:map_get
                      // EP node  3073:Ignore
                      // BDD node 158:vector_borrow
                      // EP node  3531:VectorRegisterUpdate
                      // BDD node 159:vector_return
                      meta.reg_write0 = 32w0x00000001;
                      meta.regexec_vector_register_1251982962688_0_write_3531_index0 = fcfs_ct_1249835474944_table_145_get_value_param0;
                      meta.vector_register_1251982962688_0_index = (bit<16>)(meta.regexec_vector_register_1251982962688_0_write_3531_index0);
                      meta.vector_register_1251982962688_0_op = 2;
                      // EP node  3773:BloomFilterSet
                      // BDD node 160:bf_set
                      bf_1248761733120_row_0_set_to_one_execute();
                      bf_1248761733120_row_1_set_to_one_execute();
                      bf_1248761733120_row_2_set_to_one_execute();
                      bf_1248761733120_row_3_set_to_one_execute();
                      // EP node  3962:VectorTableLookup
                      // BDD node 161:vector_borrow
                      meta.key_32b_0 = meta.dev;
                      vector_table_1253056708608_161.apply();
                      // EP node  4213:Ignore
                      // BDD node 162:vector_return
                      // EP node  5055:Forward
                      // BDD node 166:FORWARD
                      nf_dev[15:0] = vector_table_1253056708608_161_get_value_param0;
                      vector_register_1251982962688_0_tbl.apply();
                    } else {
                      // EP node  879:Else
                      // BDD node 145:map_get
                      // EP node  2909:SendToController
                      // BDD node 300:tofino_force_send_to_controller
                      if (punt_allowed0) {
                        fwd_op = fwd_op_t.FORWARD_TO_CPU;
                        build_cpu_hdr(0);
                        hdr.cpu.time = meta.time;
                        hdr.cpu.cached_insert_success0 = cached_insert_success0;
                        hdr.cpu.dev = meta.dev;
                      } else {
                        fwd_op = fwd_op_t.DROP;
                      }
                    }
                  }
                } else {
                  // EP node  314:Else
                  // BDD node 144:if
                  // EP node  976:VectorTableLookup
                  // BDD node 192:vector_borrow
                  meta.key_32b_0 = meta.dev;
                  vector_table_1253056708608_192.apply();
                  // EP node  1082:Ignore
                  // BDD node 193:vector_return
                  // EP node  1446:Forward
                  // BDD node 197:FORWARD
                  nf_dev[15:0] = vector_table_1253056708608_192_get_value_param0;
                }
              }
            } else {
              // EP node  78:Else
              // BDD node 140:if
              // EP node  6708:ParserReject
              // BDD node 200:DROP
            }
          }
        } else {
          // EP node  26:Else
          // BDD node 138:if
          // EP node  5752:ParserReject
          // BDD node 202:DROP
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
