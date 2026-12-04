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
  bit<32> cached_insert_success0;
  bit<32> dev;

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
  bit<8> data2;
  bit<8> data3;
  bit<16> data4;
  bit<32> data5;
  bit<32> data6;
}
header hdr2_h {
  bit<32> data0;
}
header hdr2_udp_rest_h {
  bit<16> len;
  bit<16> csum;
}
header hdr2_tcp_rest_h {
  bit<32> seq;
  bit<32> ack;
  bit<16> off_flags;
  bit<16> window;
  bit<16> csum;
  bit<16> urg;
}


struct synapse_ingress_headers_t {
  cpu_h cpu;
  recirc_h recirc;
  cuckoo_h cuckoo;

  hdr0_h hdr0;
  hdr1_h hdr1;
  hdr2_h hdr2;
  hdr2_udp_rest_h hdr2_udp_rest;
  hdr2_tcp_rest_h hdr2_tcp_rest;

}

struct synapse_ingress_metadata_t {
  bit<8> vector_register_1247687987200_0_op;
  bit<16> vector_register_1247687987200_0_index;
  bit<8> vector_register_1247687987200_1_op;
  bit<8> vector_register_1247687987200_2_op;
  bit<8> vector_register_1247687987200_3_op;
  bit<8> vector_register_1248761733120_0_op;
  bit<8> register_index_0;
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
  bit<32> fcfs_ct_1249835474944_key_32b_1;
  bit<16> fcfs_ct_1249835474944_key_16b_2;
  bit<16> fcfs_ct_1249835474944_key_16b_3;
  bit<32> punt_deadline; // meta.time minus the punt gate's window
  bit<32> vector_reg_value0;
  bit<32> regexec_vector_register_1247687987200_0_read_1022_index0;
  bit<32> vector_reg_value1;
  bit<16> vector_reg_value2;
  bit<16> vector_reg_value3;
  bit<16> vector_reg_value4;
  bool hit0;
  bit<16> vector_reg_value5;
  bit<32> regexec_vector_register_1247687987200_0_write_4894_index0;
  bit<16> vector_reg_value6;
  bit<16> pkt_len;
  bit<1> pc_135;
  bit<1> pc_137;
  bit<1> redo_checksum;
  bit<16> l4_len;
  bit<16> udp_residual;
  bit<16> tcp_residual;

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
  Checksum() udp_checksum;
  Checksum() tcp_checksum;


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
    meta.pc_135 = 0;
    meta.pc_137 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_135;
  }
  state parser_135 {
    transition parser_135_0;
  }
  state parser_135_0 {
    transition select (hdr.hdr0.data3) {
      16w0x0800: parser_136;
      default: parser_193;
    }
  }
  state parser_136 {
    meta.pc_135 = 1;
    pkt.extract(hdr.hdr1);
    udp_checksum.subtract({hdr.hdr1.data5, hdr.hdr1.data6});
    tcp_checksum.subtract({hdr.hdr1.data5, hdr.hdr1.data6});
    transition parser_137;
  }
  state parser_193 {
    transition reject;
  }
  state parser_137 {
    transition parser_137_0;
  }
  state parser_137_0 {
    transition select (hdr.hdr1.data3) {
      8w0x06: parser_138;
      8w0x11: parser_138;
      default: parser_191;
    }
  }
  state parser_138 {
    meta.pc_137 = 1;
    pkt.extract(hdr.hdr2);
    udp_checksum.subtract({hdr.hdr2.data0});
    tcp_checksum.subtract({hdr.hdr2.data0});
    transition select (hdr.hdr1.data3[7:0]) {
      8w0x06: parser_138_tcp_rest;
      8w0x11: parser_138_udp_rest;
      default: parser_162;
    }
  }
  state parser_138_udp_rest {
    pkt.extract(hdr.hdr2_udp_rest);
    udp_checksum.subtract({hdr.hdr2_udp_rest.csum});
    udp_checksum.subtract_all_and_deposit(meta.udp_residual);
    transition parser_162;
  }
  state parser_138_tcp_rest {
    pkt.extract(hdr.hdr2_tcp_rest);
    tcp_checksum.subtract({hdr.hdr2_tcp_rest.csum});
    tcp_checksum.subtract_all_and_deposit(meta.tcp_residual);
    transition parser_162;
  }
  state parser_191 {
    transition reject;
  }
  state parser_162 {
    transition accept;
  }

}


@pa_no_overlay("ingress", "meta.regexec_vector_register_1247687987200_0_read_1022_index0")
@pa_no_overlay("ingress", "meta.regexec_vector_register_1247687987200_0_write_4894_index0")
@pa_solitary("ingress", "meta.pc_135")
@pa_solitary("ingress", "meta.pc_137")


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

  bit<32> vector_table_1251982962688_139_get_value_param0 = 32w0;
  action vector_table_1251982962688_139_get_value(bit<32> _vector_table_1251982962688_139_get_value_param0) {
    vector_table_1251982962688_139_get_value_param0 = _vector_table_1251982962688_139_get_value_param0;
  }

  table vector_table_1251982962688_139 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1251982962688_139_get_value;
    }
    size = 36;
  }

  Hash<bit<14>>(HashAlgorithm_t.CRC32) fcfs_ct_1249835474944_hash_142;
  Hash<bit<14>>(HashAlgorithm_t.CRC32) fcfs_ct_1249835474944_hash_163;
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

  Register<bit<32>,_>(16384, 0) fcfs_ct_1249835474944_reg_key_1;
  RegisterAction<bit<32>, bit<14>, void>(fcfs_ct_1249835474944_reg_key_1) fcfs_ct_1249835474944_reg_key_1_write = {
    void apply(inout bit<32> value) {
      value = meta.fcfs_ct_1249835474944_key_32b_1;
    }
  };

  RegisterAction<bit<32>, bit<14>, bit<8>>(fcfs_ct_1249835474944_reg_key_1) fcfs_ct_1249835474944_reg_key_1_check_value = {
    void apply(inout bit<32> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_ct_1249835474944_key_32b_1) {
        match = 1;
      } else {
        match = 0;
      }
    }
  };

  Register<bit<16>,_>(16384, 0) fcfs_ct_1249835474944_reg_key_2;
  RegisterAction<bit<16>, bit<14>, void>(fcfs_ct_1249835474944_reg_key_2) fcfs_ct_1249835474944_reg_key_2_write = {
    void apply(inout bit<16> value) {
      value = meta.fcfs_ct_1249835474944_key_16b_2;
    }
  };

  RegisterAction<bit<16>, bit<14>, bit<8>>(fcfs_ct_1249835474944_reg_key_2) fcfs_ct_1249835474944_reg_key_2_check_value = {
    void apply(inout bit<16> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_ct_1249835474944_key_16b_2) {
        match = 1;
      } else {
        match = 0;
      }
    }
  };

  Register<bit<16>,_>(16384, 0) fcfs_ct_1249835474944_reg_key_3;
  RegisterAction<bit<16>, bit<14>, void>(fcfs_ct_1249835474944_reg_key_3) fcfs_ct_1249835474944_reg_key_3_write = {
    void apply(inout bit<16> value) {
      value = meta.fcfs_ct_1249835474944_key_16b_3;
    }
  };

  RegisterAction<bit<16>, bit<14>, bit<8>>(fcfs_ct_1249835474944_reg_key_3) fcfs_ct_1249835474944_reg_key_3_check_value = {
    void apply(inout bit<16> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_ct_1249835474944_key_16b_3) {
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

  Register<bit<32>,_>(65536, 0) vector_register_1247687987200_0;
  Register<bit<32>,_>(65536, 0) vector_register_1247687987200_1;
  Register<bit<16>,_>(65536, 0) vector_register_1247687987200_2;
  Register<bit<16>,_>(65536, 0) vector_register_1247687987200_3;

  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_0) vector_register_1247687987200_0_read_1022 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1247687987200_0_read_1022() {
    meta.vector_reg_value0 = vector_register_1247687987200_0_read_1022.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  RegisterAction<bit<32>, bit<32>, bit<32>>(vector_register_1247687987200_1) vector_register_1247687987200_1_read_1022 = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1247687987200_1_read_1022() {
    meta.vector_reg_value1 = vector_register_1247687987200_1_read_1022.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1247687987200_2) vector_register_1247687987200_2_read_1022 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1247687987200_2_read_1022() {
    meta.vector_reg_value2 = vector_register_1247687987200_2_read_1022.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1247687987200_3) vector_register_1247687987200_3_read_1022 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1247687987200_3_read_1022() {
    meta.vector_reg_value3 = vector_register_1247687987200_3_read_1022.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  Register<bit<16>,_>(32, 0) vector_register_1248761733120_0;

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1248761733120_0) vector_register_1248761733120_0_read_2833 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1248761733120_0_read_2833() {
    meta.vector_reg_value4 = vector_register_1248761733120_0_read_2833.execute((bit<32>)meta.register_index_0);
  }
  action rewrite_151() {
    hdr.hdr2.data0 = hdr.hdr2.data0[31:24] ++ hdr.hdr2.data0[23:16] ++ meta.vector_reg_value2;
  }
  action rewrite_152() {
    hdr.hdr1.data6 = meta.vector_reg_value0;
  }
  bit<32> fcfs_ct_1249835474944_table_163_get_value_param0 = 32w0;
  action fcfs_ct_1249835474944_table_163_get_value(bit<32> _fcfs_ct_1249835474944_table_163_get_value_param0) {
    fcfs_ct_1249835474944_table_163_get_value_param0 = _fcfs_ct_1249835474944_table_163_get_value_param0;
  }

  table fcfs_ct_1249835474944_table_163 {
    key = {
      meta.fcfs_ct_1249835474944_key_32b_0: exact;
      meta.fcfs_ct_1249835474944_key_32b_1: exact;
      meta.fcfs_ct_1249835474944_key_16b_2: exact;
      meta.fcfs_ct_1249835474944_key_16b_3: exact;
    }
    actions = {
      fcfs_ct_1249835474944_table_163_get_value;
    }
    size = 72818;
    idle_timeout = true;
  }

  bit<14> fcfs_ct_1249835474944_hash_163_value;
  action fcfs_ct_1249835474944_hash_163_calc() {
    fcfs_ct_1249835474944_hash_163_value = fcfs_ct_1249835474944_hash_163.get({
      meta.fcfs_ct_1249835474944_key_32b_0,
      meta.fcfs_ct_1249835474944_key_32b_1,
      meta.fcfs_ct_1249835474944_key_16b_2,
      meta.fcfs_ct_1249835474944_key_16b_3
      });
      fcfs_ct_1249835474944_table_163_get_value_param0[13:0] = fcfs_ct_1249835474944_hash_163_value;
  }
  bool punt_allowed0 = true;
  bit<8> match_counter0 = 0;
  action fcfs_ct_1249835474944_check_key_0_163() {
    match_counter0 = match_counter0 + fcfs_ct_1249835474944_reg_key_0_check_value.execute(fcfs_ct_1249835474944_hash_163_value);
  }
  action fcfs_ct_1249835474944_check_key_1_163() {
    match_counter0 = match_counter0 + fcfs_ct_1249835474944_reg_key_1_check_value.execute(fcfs_ct_1249835474944_hash_163_value);
  }
  action fcfs_ct_1249835474944_check_key_2_163() {
    match_counter0 = match_counter0 + fcfs_ct_1249835474944_reg_key_2_check_value.execute(fcfs_ct_1249835474944_hash_163_value);
  }
  action fcfs_ct_1249835474944_check_key_3_163() {
    match_counter0 = match_counter0 + fcfs_ct_1249835474944_reg_key_3_check_value.execute(fcfs_ct_1249835474944_hash_163_value);
  }
  action punt_gate_8130() {
    punt_allowed0 = fcfs_ct_1249835474944_reg_punt_gate_claim_if_stale.execute(fcfs_ct_1249835474944_hash_163_value);
  }

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1248761733120_0) vector_register_1248761733120_0_read_1803 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1248761733120_0_read_1803() {
    meta.vector_reg_value4 = vector_register_1248761733120_0_read_1803.execute((bit<32>)meta.register_index_0);
  }
  action rewrite_185() {
  }
  action rewrite_186() {
    hdr.hdr1.data5 = 32w0x01020304;
  }

  RegisterAction<bit<32>, bit<32>, void>(vector_register_1247687987200_0) vector_register_1247687987200_0_write_4894 = {
    void apply(inout bit<32> value) {
      value = hdr.hdr1.data5;
    }
  };

  action regexec_vector_register_1247687987200_0_write_4894() {
    vector_register_1247687987200_0_write_4894.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  RegisterAction<bit<32>, bit<32>, void>(vector_register_1247687987200_1) vector_register_1247687987200_1_write_4894 = {
    void apply(inout bit<32> value) {
      value = hdr.hdr1.data6;
    }
  };

  action regexec_vector_register_1247687987200_1_write_4894() {
    vector_register_1247687987200_1_write_4894.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  RegisterAction<bit<16>, bit<32>, void>(vector_register_1247687987200_2) vector_register_1247687987200_2_write_4894 = {
    void apply(inout bit<16> value) {
      value = hdr.hdr2.data0[31:16];
    }
  };

  action regexec_vector_register_1247687987200_2_write_4894() {
    vector_register_1247687987200_2_write_4894.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }
  RegisterAction<bit<16>, bit<32>, void>(vector_register_1247687987200_3) vector_register_1247687987200_3_write_4894 = {
    void apply(inout bit<16> value) {
      value = hdr.hdr2.data0[15:0];
    }
  };

  action regexec_vector_register_1247687987200_3_write_4894() {
    vector_register_1247687987200_3_write_4894.execute((bit<32>)meta.vector_register_1247687987200_0_index);
  }

  RegisterAction<bit<16>, bit<32>, bit<16>>(vector_register_1248761733120_0) vector_register_1248761733120_0_read_5462 = {
    void apply(inout bit<16> value, out bit<16> out_value) {
      out_value = value;
    }
  };


  action regexec_vector_register_1248761733120_0_read_5462() {
    meta.vector_reg_value4 = vector_register_1248761733120_0_read_5462.execute((bit<32>)meta.register_index_0);
  }
  action rewrite_177() {
  }
  action rewrite_178() {
    hdr.hdr1.data5 = 32w0x01020304;
  }

  table vector_register_1247687987200_0_tbl {
    key = { meta.vector_register_1247687987200_0_op: exact; }
    actions = { regexec_vector_register_1247687987200_0_read_1022; regexec_vector_register_1247687987200_0_write_4894; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247687987200_0_read_1022();
      2 : regexec_vector_register_1247687987200_0_write_4894();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1247687987200_1_tbl {
    key = { meta.vector_register_1247687987200_1_op: exact; }
    actions = { regexec_vector_register_1247687987200_1_read_1022; regexec_vector_register_1247687987200_1_write_4894; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247687987200_1_read_1022();
      2 : regexec_vector_register_1247687987200_1_write_4894();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1247687987200_2_tbl {
    key = { meta.vector_register_1247687987200_2_op: exact; }
    actions = { regexec_vector_register_1247687987200_2_read_1022; regexec_vector_register_1247687987200_2_write_4894; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247687987200_2_read_1022();
      2 : regexec_vector_register_1247687987200_2_write_4894();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1247687987200_3_tbl {
    key = { meta.vector_register_1247687987200_3_op: exact; }
    actions = { regexec_vector_register_1247687987200_3_read_1022; regexec_vector_register_1247687987200_3_write_4894; NoAction; }
    const entries = {
      1 : regexec_vector_register_1247687987200_3_read_1022();
      2 : regexec_vector_register_1247687987200_3_write_4894();
    }
    default_action = NoAction();
    size = 2;
  }
  table vector_register_1248761733120_0_tbl {
    key = { meta.vector_register_1248761733120_0_op: exact; }
    actions = { regexec_vector_register_1248761733120_0_read_2833; regexec_vector_register_1248761733120_0_read_1803; regexec_vector_register_1248761733120_0_read_5462; NoAction; }
    const entries = {
      1 : regexec_vector_register_1248761733120_0_read_2833();
      2 : regexec_vector_register_1248761733120_0_read_1803();
      3 : regexec_vector_register_1248761733120_0_read_5462();
    }
    default_action = NoAction();
    size = 3;
  }
  apply {
    meta.punt_deadline = meta.time - 128;
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data0[15:0] + 14;
    }
    meta.redo_checksum = 0;

    ingress_port_to_nf_dev.apply();


    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

    } else {

      // EP node  0:Ignore
      // BDD node 133:expire_items_single_map
      // EP node  4:ParserExtraction
      // BDD node 134:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  13:ParserCondition
        // BDD node 135:if
        if (meta.pc_135 == 1) {
          // EP node  14:Then
          // BDD node 135:if
          // EP node  26:ParserExtraction
          // BDD node 136:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  52:ParserCondition
            // BDD node 137:if
            if (meta.pc_137 == 1) {
              // EP node  53:Then
              // BDD node 137:if
              // EP node  83:ParserExtraction
              // BDD node 138:packet_borrow_next_chunk
              if(hdr.hdr2.isValid()) {
                // EP node  169:VectorTableLookup
                // BDD node 139:vector_borrow
                meta.key_32b_0 = meta.dev;
                vector_table_1251982962688_139.apply();
                // EP node  228:Ignore
                // BDD node 140:vector_return
                // EP node  304:If
                // BDD node 141:if
                if ((32w0x00000000) == (vector_table_1251982962688_139_get_value_param0)){
                  // EP node  305:Then
                  // BDD node 141:if
                  // EP node  546:FCFSCachedTableIsIndexAllocated
                  // BDD node 142:dchain_is_index_allocated
                  bit<32> index0 = (bit<32>)(hdr.hdr2.data0[15:0]);
                  bit<32> is_allocated0 = 0;
                  if(fcfs_ct_1249835474944_reg_liveness_query_timestamp.execute(index0)) {
                    is_allocated0 = 1;
                  }
                  // EP node  908:If
                  // BDD node 143:if
                  if ((32w0x00000000) != (is_allocated0)){
                    // EP node  909:Then
                    // BDD node 143:if
                    // EP node  1022:VectorRegisterLookup
                    // BDD node 144:vector_borrow
                    meta.regexec_vector_register_1247687987200_0_read_1022_index0 = index0;
                    meta.vector_register_1247687987200_0_index = (bit<16>)(meta.regexec_vector_register_1247687987200_0_read_1022_index0);
                    meta.vector_register_1247687987200_0_op = 1;
                    meta.vector_register_1247687987200_1_op = 1;
                    meta.vector_register_1247687987200_2_op = 1;
                    meta.vector_register_1247687987200_3_op = 1;
                    vector_register_1247687987200_0_tbl.apply();
                    vector_register_1247687987200_1_tbl.apply();
                    vector_register_1247687987200_2_tbl.apply();
                    vector_register_1247687987200_3_tbl.apply();
                    // EP node  1171:Ignore
                    // BDD node 145:vector_return
                    // EP node  1268:Ignore
                    // BDD node 146:dchain_rejuvenate_index
                    // EP node  1397:If
                    // BDD node 147:if
                    bool cond0 = false;
                    if ((meta.vector_reg_value1) == (hdr.hdr1.data5)){
                      if ((meta.vector_reg_value3) == (hdr.hdr2.data0[31:16])){
                        cond0 = true;
                      }
                    }
                    if (cond0) {
                      // EP node  1398:Then
                      // BDD node 147:if
                      // EP node  2695:ChecksumUpdate
                      // BDD node 148:nf_set_rte_ipv4_udptcp_checksum
                      // EP node  2833:VectorRegisterLookup
                      // BDD node 149:vector_borrow
                      meta.register_index_0 = (bit<8>)(meta.dev);
                      meta.vector_register_1248761733120_0_op = 1;
                      // EP node  2975:Ignore
                      // BDD node 150:vector_return
                      // EP node  3203:ModifyHeader
                      // BDD node 151:packet_return_chunk
                      rewrite_151();
                      // EP node  3394:ModifyHeader
                      // BDD node 152:packet_return_chunk
                      rewrite_152();
                      // EP node  3694:Forward
                      // BDD node 154:FORWARD
                      meta.redo_checksum = 1;
                      meta.l4_len = 16w4;
                      vector_register_1248761733120_0_tbl.apply();
                      nf_dev[15:0] = meta.vector_reg_value4;
                    } else {
                      // EP node  1399:Else
                      // BDD node 147:if
                      // EP node  4245:Drop
                      // BDD node 158:DROP
                      fwd_op = fwd_op_t.DROP;
                    }
                  } else {
                    // EP node  910:Else
                    // BDD node 143:if
                    // EP node  8619:Drop
                    // BDD node 162:DROP
                    fwd_op = fwd_op_t.DROP;
                  }
                } else {
                  // EP node  306:Else
                  // BDD node 141:if
                  // EP node  813:FCFSCachedTableReadInsert
                  // BDD node 163:map_get
                  meta.fcfs_ct_1249835474944_key_32b_0 = hdr.hdr1.data5;
                  meta.fcfs_ct_1249835474944_key_32b_1 = hdr.hdr1.data6;
                  meta.fcfs_ct_1249835474944_key_16b_2 = hdr.hdr2.data0[31:16];
                  meta.fcfs_ct_1249835474944_key_16b_3 = hdr.hdr2.data0[15:0];
                  meta.hit0 = fcfs_ct_1249835474944_table_163.apply().hit;
                  bit<32> cached_insert_success0 = 0;
                  if (!meta.hit0) {
                    fcfs_ct_1249835474944_hash_163_calc();
                    bool fcfs_ct_is_alive0 = fcfs_ct_1249835474944_reg_liveness_query_and_refresh_timestamp.execute(fcfs_ct_1249835474944_table_163_get_value_param0);
                    if (fcfs_ct_is_alive0) {
                      fcfs_ct_1249835474944_check_key_0_163();
                      fcfs_ct_1249835474944_check_key_1_163();
                      fcfs_ct_1249835474944_check_key_2_163();
                      fcfs_ct_1249835474944_check_key_3_163();
                      if (match_counter0 == 4) {
                        meta.hit0 = true;
                      }
                      else {
                        punt_gate_8130();
                      }
                    } else {
                      fcfs_ct_1249835474944_reg_key_0_write.execute(fcfs_ct_1249835474944_hash_163_value);
                      fcfs_ct_1249835474944_reg_key_1_write.execute(fcfs_ct_1249835474944_hash_163_value);
                      fcfs_ct_1249835474944_reg_key_2_write.execute(fcfs_ct_1249835474944_hash_163_value);
                      fcfs_ct_1249835474944_reg_key_3_write.execute(fcfs_ct_1249835474944_hash_163_value);
                      cached_insert_success0 = 1;
                    }
                  }
                  // EP node  814:If
                  // BDD node 163:map_get
                  if (meta.hit0){
                    // EP node  815:Then
                    // BDD node 163:map_get
                    // EP node  1507:Ignore
                    // BDD node 181:dchain_rejuvenate_index
                    // EP node  1686:ChecksumUpdate
                    // BDD node 182:nf_set_rte_ipv4_udptcp_checksum
                    // EP node  1803:VectorRegisterLookup
                    // BDD node 183:vector_borrow
                    meta.register_index_0 = (bit<8>)(meta.dev);
                    meta.vector_register_1248761733120_0_op = 2;
                    // EP node  1959:Ignore
                    // BDD node 184:vector_return
                    // EP node  2154:ModifyHeader
                    // BDD node 185:packet_return_chunk
                    rewrite_185();
                    @in_hash { hdr.hdr2.data0 = fcfs_ct_1249835474944_table_163_get_value_param0[15:8] ++ fcfs_ct_1249835474944_table_163_get_value_param0[7:0] ++ hdr.hdr2.data0[15:8] ++ hdr.hdr2.data0[7:0]; }
                    // EP node  2318:ModifyHeader
                    // BDD node 186:packet_return_chunk
                    rewrite_186();
                    // EP node  2576:Forward
                    // BDD node 188:FORWARD
                    meta.redo_checksum = 1;
                    meta.l4_len = 16w4;
                    vector_register_1248761733120_0_tbl.apply();
                    nf_dev[15:0] = meta.vector_reg_value4;
                  } else {
                    // EP node  816:Else
                    // BDD node 163:map_get
                    // EP node  817:If
                    // BDD node 163:map_get
                    if ((cached_insert_success0) != (32w0x00000000)){
                      // EP node  818:Then
                      // BDD node 163:map_get
                      // EP node  4486:Ignore
                      // BDD node 171:vector_borrow
                      // EP node  4894:VectorRegisterUpdate
                      // BDD node 173:vector_return
                      meta.regexec_vector_register_1247687987200_0_write_4894_index0 = fcfs_ct_1249835474944_table_163_get_value_param0;
                      meta.vector_register_1247687987200_0_index = (bit<16>)(meta.regexec_vector_register_1247687987200_0_write_4894_index0);
                      meta.vector_register_1247687987200_0_op = 2;
                      meta.vector_register_1247687987200_1_op = 2;
                      meta.vector_register_1247687987200_2_op = 2;
                      meta.vector_register_1247687987200_3_op = 2;
                      // EP node  5242:ChecksumUpdate
                      // BDD node 174:nf_set_rte_ipv4_udptcp_checksum
                      // EP node  5462:VectorRegisterLookup
                      // BDD node 175:vector_borrow
                      meta.register_index_0 = (bit<8>)(meta.dev);
                      meta.vector_register_1248761733120_0_op = 3;
                      // EP node  5686:Ignore
                      // BDD node 176:vector_return
                      // EP node  6050:ModifyHeader
                      // BDD node 177:packet_return_chunk
                      rewrite_177();
                      // EP node  6814:Forward
                      // BDD node 180:FORWARD
                      meta.redo_checksum = 1;
                      meta.l4_len = 16w4;
                      vector_register_1247687987200_0_tbl.apply();
                      // EP node  6350:ModifyHeader
                      // BDD node 178:packet_return_chunk
                      rewrite_178();
                      vector_register_1247687987200_1_tbl.apply();
                      vector_register_1247687987200_2_tbl.apply();
                      vector_register_1247687987200_3_tbl.apply();
                      @in_hash { hdr.hdr2.data0 = meta.regexec_vector_register_1247687987200_0_write_4894_index0[15:8] ++ meta.regexec_vector_register_1247687987200_0_write_4894_index0[7:0] ++ hdr.hdr2.data0[15:8] ++ hdr.hdr2.data0[7:0]; }
                      vector_register_1248761733120_0_tbl.apply();
                      nf_dev[15:0] = meta.vector_reg_value4;
                    } else {
                      // EP node  819:Else
                      // BDD node 163:map_get
                      // EP node  4356:SendToController
                      // BDD node 281:tofino_force_send_to_controller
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
                }
              }
            } else {
              // EP node  54:Else
              // BDD node 137:if
              // EP node  8233:ParserReject
              // BDD node 191:DROP
            }
          }
        } else {
          // EP node  15:Else
          // BDD node 135:if
          // EP node  7629:ParserReject
          // BDD node 193:DROP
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
  Checksum() ipv4_checksum;
  Checksum() udp_checksum;
  Checksum() tcp_checksum;

  apply {
    if (hdr.hdr1.isValid()) {
      hdr.hdr1.data4 = ipv4_checksum.update({hdr.hdr1.data0, hdr.hdr1.data1, hdr.hdr1.data2, hdr.hdr1.data3, hdr.hdr1.data5, hdr.hdr1.data6});
      if (hdr.hdr2_udp_rest.isValid()) {
        hdr.hdr2_udp_rest.csum = udp_checksum.update({hdr.hdr1.data5, hdr.hdr1.data6, hdr.hdr2.data0, meta.udp_residual});
      }
      if (hdr.hdr2_tcp_rest.isValid()) {
        hdr.hdr2_tcp_rest.csum = tcp_checksum.update({hdr.hdr1.data5, hdr.hdr1.data6, hdr.hdr2.data0, meta.tcp_residual});
      }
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
