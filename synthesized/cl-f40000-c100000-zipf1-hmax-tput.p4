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
  bit<32> f32_0;
  bit<32> dev;

}

header recirc_h {
  bit<16> code_path;
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> f32_0;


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
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<32> key_32b_0;
  bit<32> fcfs_cs_1249835474944_key_32b_0;
  bit<32> fcfs_cs_1249835474944_key_32b_1;
  bit<32> fcfs_cs_1249835474944_key_32b_2;
  bit<32> punt_deadline; // meta.time minus the punt gate's window
  bool hit0;
  bit<64> key_64b_0;
  bit<16> pkt_len;
  bit<1> pc_137;
  bit<1> pc_139;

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
    meta.pc_137 = 0;
    meta.pc_139 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_137;
  }
  state parser_137 {
    transition parser_137_0;
  }
  state parser_137_0 {
    transition select (hdr.hdr0.data3) {
      16w0x0800: parser_138;
      default: parser_187;
    }
  }
  state parser_138 {
    meta.pc_137 = 1;
    pkt.extract(hdr.hdr1);
    transition parser_139;
  }
  state parser_187 {
    transition reject;
  }
  state parser_139 {
    transition parser_139_0;
  }
  state parser_139_0 {
    transition select (hdr.hdr1.data2[23:16]) {
      8w0x06: parser_140;
      8w0x11: parser_140;
      default: parser_185;
    }
  }
  state parser_140 {
    meta.pc_139 = 1;
    pkt.extract(hdr.hdr2);
    transition parser_182;
  }
  state parser_185 {
    transition reject;
  }
  state parser_182 {
    transition accept;
  }

}


@pa_solitary("ingress", "meta.pc_137")
@pa_solitary("ingress", "meta.pc_139")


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

  bit<32> vector_table_1248761733120_141_get_value_param0 = 32w0;
  action vector_table_1248761733120_141_get_value(bit<32> _vector_table_1248761733120_141_get_value_param0) {
    vector_table_1248761733120_141_get_value_param0 = _vector_table_1248761733120_141_get_value_param0;
  }

  table vector_table_1248761733120_141 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1248761733120_141_get_value;
    }
    size = 36;
  }

  Hash<bit<16>>(HashAlgorithm_t.CRC32) fcfs_cs_1249835474944_hash_144;
  Hash<bit<16>>(HashAlgorithm_t.CRC32) fcfs_cs_1249835474944_hash_149;
  Register<bit<32>,_>(65536, 0) fcfs_cs_1249835474944_reg_liveness;
  RegisterAction<bit<32>, bit<16>, bool>(fcfs_cs_1249835474944_reg_liveness) fcfs_cs_1249835474944_reg_liveness_query_timestamp = {
    void apply(inout bit<32> alarm, out bool was_alive) {
      if (meta.time > alarm) {
        was_alive = false;
      } else {
        was_alive = true;
      }
    }
  };

  RegisterAction<bit<32>, bit<16>, bool>(fcfs_cs_1249835474944_reg_liveness) fcfs_cs_1249835474944_reg_liveness_query_and_refresh_timestamp = {
    void apply(inout bit<32> alarm, out bool was_alive) {
      if (meta.time > alarm) {
        was_alive = false;
      } else {
        was_alive = true;
      }
      alarm = meta.time + 16384;
    }
  };

  Register<bit<32>,_>(65536, 0) fcfs_cs_1249835474944_reg_key_0;
  RegisterAction<bit<32>, bit<16>, void>(fcfs_cs_1249835474944_reg_key_0) fcfs_cs_1249835474944_reg_key_0_write = {
    void apply(inout bit<32> value) {
      value = meta.fcfs_cs_1249835474944_key_32b_0;
    }
  };

  RegisterAction<bit<32>, bit<16>, bit<8>>(fcfs_cs_1249835474944_reg_key_0) fcfs_cs_1249835474944_reg_key_0_check_value = {
    void apply(inout bit<32> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_cs_1249835474944_key_32b_0) {
        match = 1;
      } else {
        match = 0;
      }
    }
  };

  Register<bit<32>,_>(65536, 0) fcfs_cs_1249835474944_reg_key_1;
  RegisterAction<bit<32>, bit<16>, void>(fcfs_cs_1249835474944_reg_key_1) fcfs_cs_1249835474944_reg_key_1_write = {
    void apply(inout bit<32> value) {
      value = meta.fcfs_cs_1249835474944_key_32b_1;
    }
  };

  RegisterAction<bit<32>, bit<16>, bit<8>>(fcfs_cs_1249835474944_reg_key_1) fcfs_cs_1249835474944_reg_key_1_check_value = {
    void apply(inout bit<32> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_cs_1249835474944_key_32b_1) {
        match = 1;
      } else {
        match = 0;
      }
    }
  };

  Register<bit<32>,_>(65536, 0) fcfs_cs_1249835474944_reg_key_2;
  RegisterAction<bit<32>, bit<16>, void>(fcfs_cs_1249835474944_reg_key_2) fcfs_cs_1249835474944_reg_key_2_write = {
    void apply(inout bit<32> value) {
      value = meta.fcfs_cs_1249835474944_key_32b_2;
    }
  };

  RegisterAction<bit<32>, bit<16>, bit<8>>(fcfs_cs_1249835474944_reg_key_2) fcfs_cs_1249835474944_reg_key_2_check_value = {
    void apply(inout bit<32> curr_value, out bit<8> match) {
      if (curr_value == meta.fcfs_cs_1249835474944_key_32b_2) {
        match = 1;
      } else {
        match = 0;
      }
    }
  };

  Register<bit<32>,_>(65536, 0) fcfs_cs_1249835474944_reg_punt_gate;
  RegisterAction<bit<32>, bit<16>, bool>(fcfs_cs_1249835474944_reg_punt_gate) fcfs_cs_1249835474944_reg_punt_gate_claim_if_stale = {
    void apply(inout bit<32> stamp, out bool claimed) {
      if (stamp < meta.punt_deadline) {
        claimed = true;
        stamp = meta.time;
      } else {
        claimed = false;
      }
    }
  };

  table fcfs_cs_1249835474944_table_144 {
    key = {
      meta.fcfs_cs_1249835474944_key_32b_0: exact;
      meta.fcfs_cs_1249835474944_key_32b_1: exact;
      meta.fcfs_cs_1249835474944_key_32b_2: exact;
    }
    actions = {
       NoAction;
    }
    size = 72818;
    idle_timeout = true;
  }

  bit<16> fcfs_cs_1249835474944_hash_144_value;
  action fcfs_cs_1249835474944_hash_144_calc() {
    fcfs_cs_1249835474944_hash_144_value = fcfs_cs_1249835474944_hash_144.get({
      meta.fcfs_cs_1249835474944_key_32b_0,
      meta.fcfs_cs_1249835474944_key_32b_1,
      meta.fcfs_cs_1249835474944_key_32b_2
      });
  }
  bit<8> match_counter0 = 0;
  action fcfs_cs_1249835474944_check_key_0_144() {
    match_counter0 = match_counter0 + fcfs_cs_1249835474944_reg_key_0_check_value.execute(fcfs_cs_1249835474944_hash_144_value);
  }
  action fcfs_cs_1249835474944_check_key_1_144() {
    match_counter0 = match_counter0 + fcfs_cs_1249835474944_reg_key_1_check_value.execute(fcfs_cs_1249835474944_hash_144_value);
  }
  action fcfs_cs_1249835474944_check_key_2_144() {
    match_counter0 = match_counter0 + fcfs_cs_1249835474944_reg_key_2_check_value.execute(fcfs_cs_1249835474944_hash_144_value);
  }
  Register<bit<32>,_>(1024, 0) cms_1251982962688_row_0;
  Register<bit<32>,_>(1024, 0) cms_1251982962688_row_1;
  Register<bit<32>,_>(1024, 0) cms_1251982962688_row_2;
  Register<bit<32>,_>(1024, 0) cms_1251982962688_row_3;

  bit<10> cms_1251982962688_hash_0_value;
  bit<10> cms_1251982962688_hash_1_value;
  bit<10> cms_1251982962688_hash_2_value;
  bit<10> cms_1251982962688_hash_3_value;

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_0) cms_1251982962688_row_0_inc_and_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = value + 1;
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_0_inc_and_read_value;
  action cms_1251982962688_row_0_inc_and_read_execute() {
    cms_1251982962688_row_0_inc_and_read_value = cms_1251982962688_row_0_inc_and_read.execute(cms_1251982962688_hash_0_value);
  }

  RegisterAction<bit<32>, bit<10>, void>(cms_1251982962688_row_0) cms_1251982962688_row_0_inc = {
    void apply(inout bit<32> value) {
      value = value + 1;
    }
  };

  action cms_1251982962688_row_0_inc_execute() {
    cms_1251982962688_row_0_inc.execute(cms_1251982962688_hash_0_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_0) cms_1251982962688_row_0_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_0_read_value;
  action cms_1251982962688_row_0_read_execute() {
    cms_1251982962688_row_0_read_value = cms_1251982962688_row_0_read.execute(cms_1251982962688_hash_0_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_1) cms_1251982962688_row_1_inc_and_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = value + 1;
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_1_inc_and_read_value;
  action cms_1251982962688_row_1_inc_and_read_execute() {
    cms_1251982962688_row_1_inc_and_read_value = cms_1251982962688_row_1_inc_and_read.execute(cms_1251982962688_hash_1_value);
  }

  RegisterAction<bit<32>, bit<10>, void>(cms_1251982962688_row_1) cms_1251982962688_row_1_inc = {
    void apply(inout bit<32> value) {
      value = value + 1;
    }
  };

  action cms_1251982962688_row_1_inc_execute() {
    cms_1251982962688_row_1_inc.execute(cms_1251982962688_hash_1_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_1) cms_1251982962688_row_1_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_1_read_value;
  action cms_1251982962688_row_1_read_execute() {
    cms_1251982962688_row_1_read_value = cms_1251982962688_row_1_read.execute(cms_1251982962688_hash_1_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_2) cms_1251982962688_row_2_inc_and_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = value + 1;
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_2_inc_and_read_value;
  action cms_1251982962688_row_2_inc_and_read_execute() {
    cms_1251982962688_row_2_inc_and_read_value = cms_1251982962688_row_2_inc_and_read.execute(cms_1251982962688_hash_2_value);
  }

  RegisterAction<bit<32>, bit<10>, void>(cms_1251982962688_row_2) cms_1251982962688_row_2_inc = {
    void apply(inout bit<32> value) {
      value = value + 1;
    }
  };

  action cms_1251982962688_row_2_inc_execute() {
    cms_1251982962688_row_2_inc.execute(cms_1251982962688_hash_2_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_2) cms_1251982962688_row_2_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_2_read_value;
  action cms_1251982962688_row_2_read_execute() {
    cms_1251982962688_row_2_read_value = cms_1251982962688_row_2_read.execute(cms_1251982962688_hash_2_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_3) cms_1251982962688_row_3_inc_and_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      value = value + 1;
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_3_inc_and_read_value;
  action cms_1251982962688_row_3_inc_and_read_execute() {
    cms_1251982962688_row_3_inc_and_read_value = cms_1251982962688_row_3_inc_and_read.execute(cms_1251982962688_hash_3_value);
  }

  RegisterAction<bit<32>, bit<10>, void>(cms_1251982962688_row_3) cms_1251982962688_row_3_inc = {
    void apply(inout bit<32> value) {
      value = value + 1;
    }
  };

  action cms_1251982962688_row_3_inc_execute() {
    cms_1251982962688_row_3_inc.execute(cms_1251982962688_hash_3_value);
  }

  RegisterAction<bit<32>, bit<10>, bit<32>>(cms_1251982962688_row_3) cms_1251982962688_row_3_read = {
    void apply(inout bit<32> value, out bit<32> out_value) {
      out_value = value;
    }
  };

  bit<32> cms_1251982962688_row_3_read_value;
  action cms_1251982962688_row_3_read_execute() {
    cms_1251982962688_row_3_read_value = cms_1251982962688_row_3_read.execute(cms_1251982962688_hash_3_value);
  }

  Hash<bit<10>>(HashAlgorithm_t.CRC32) cms_1251982962688_hash_0_2086;
  CRCPolynomial<bit<32>>(32w0x7b17a39f, true, false, false, 32w0xffffffff, 32w0xffffffff) cms_1251982962688_hash_1_2086_poly; // p1
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, cms_1251982962688_hash_1_2086_poly) cms_1251982962688_hash_1_2086;
  CRCPolynomial<bit<32>>(32w0x99f29aad, true, false, false, 32w0xffffffff, 32w0xffffffff) cms_1251982962688_hash_2_2086_poly; // p2
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, cms_1251982962688_hash_2_2086_poly) cms_1251982962688_hash_2_2086;
  CRCPolynomial<bit<32>>(32w0x21bca2c3, true, false, false, 32w0xffffffff, 32w0xffffffff) cms_1251982962688_hash_3_2086_poly; // p3
  Hash<bit<10>>(HashAlgorithm_t.CUSTOM, cms_1251982962688_hash_3_2086_poly) cms_1251982962688_hash_3_2086;

  action cms_1251982962688_hash_0_2086_calc_2086() {
    cms_1251982962688_hash_0_value = cms_1251982962688_hash_0_2086.get({
      meta.key_64b_0
    });
  }
  action cms_1251982962688_hash_1_2086_calc_2086() {
    cms_1251982962688_hash_1_value = cms_1251982962688_hash_1_2086.get({
      meta.key_64b_0
    });
  }
  action cms_1251982962688_hash_2_2086_calc_2086() {
    cms_1251982962688_hash_2_value = cms_1251982962688_hash_2_2086.get({
      meta.key_64b_0
    });
  }
  action cms_1251982962688_hash_3_2086_calc_2086() {
    cms_1251982962688_hash_3_value = cms_1251982962688_hash_3_2086.get({
      meta.key_64b_0
    });
  }
  bit<16> fcfs_cs_1249835474944_hash_149_value;
  action fcfs_cs_1249835474944_hash_149_calc() {
    fcfs_cs_1249835474944_hash_149_value = fcfs_cs_1249835474944_hash_149.get({
      meta.fcfs_cs_1249835474944_key_32b_0,
      meta.fcfs_cs_1249835474944_key_32b_1,
      meta.fcfs_cs_1249835474944_key_32b_2
      });
  }
  bool punt_allowed0 = true;
  action punt_gate_23700() {
    punt_allowed0 = fcfs_cs_1249835474944_reg_punt_gate_claim_if_stale.execute(fcfs_cs_1249835474944_hash_149_value);
  }
  bit<16> vector_table_1246614245376_160_get_value_param0 = 16w0;
  action vector_table_1246614245376_160_get_value(bit<16> _vector_table_1246614245376_160_get_value_param0) {
    vector_table_1246614245376_160_get_value_param0 = _vector_table_1246614245376_160_get_value_param0;
  }

  table vector_table_1246614245376_160 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1246614245376_160_get_value;
    }
    size = 36;
  }

  bit<16> vector_table_1246614245376_171_get_value_param0 = 16w0;
  action vector_table_1246614245376_171_get_value(bit<16> _vector_table_1246614245376_171_get_value_param0) {
    vector_table_1246614245376_171_get_value_param0 = _vector_table_1246614245376_171_get_value_param0;
  }

  table vector_table_1246614245376_171 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1246614245376_171_get_value;
    }
    size = 36;
  }

  bit<16> vector_table_1246614245376_177_get_value_param0 = 16w0;
  action vector_table_1246614245376_177_get_value(bit<16> _vector_table_1246614245376_177_get_value_param0) {
    vector_table_1246614245376_177_get_value_param0 = _vector_table_1246614245376_177_get_value_param0;
  }

  table vector_table_1246614245376_177 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1246614245376_177_get_value;
    }
    size = 36;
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
      if (hdr.recirc.code_path == 0) {
        // EP node  2370:FCFSCachedSetInsert
        // BDD node 149:dchain_allocate_new_index
        meta.fcfs_cs_1249835474944_key_32b_0 = hdr.hdr1.data3;
        meta.fcfs_cs_1249835474944_key_32b_1 = hdr.hdr1.data4;
        meta.fcfs_cs_1249835474944_key_32b_2 = hdr.hdr2.data0;
        bit<32> cached_insert_success0 = 0;
        fcfs_cs_1249835474944_hash_149_calc();
        bool fcfs_cs_is_alive1 = fcfs_cs_1249835474944_reg_liveness_query_and_refresh_timestamp.execute(fcfs_cs_1249835474944_hash_149_value);
        if (!fcfs_cs_is_alive1) {
          fcfs_cs_1249835474944_reg_key_0_write.execute(fcfs_cs_1249835474944_hash_149_value);
          fcfs_cs_1249835474944_reg_key_1_write.execute(fcfs_cs_1249835474944_hash_149_value);
          fcfs_cs_1249835474944_reg_key_2_write.execute(fcfs_cs_1249835474944_hash_149_value);
          cached_insert_success0 = 1;
        }
        else {
          punt_gate_23700();
        }
        // EP node  2371:If
        // BDD node 149:dchain_allocate_new_index
        if ((cached_insert_success0) != (32w0x00000000)){
          // EP node  2372:Then
          // BDD node 149:dchain_allocate_new_index
          // EP node  2461:VectorTableLookup
          // BDD node 160:vector_borrow
          meta.key_32b_0 = meta.dev;
          vector_table_1246614245376_160.apply();
          // EP node  2594:Ignore
          // BDD node 161:vector_return
          // EP node  3179:Forward
          // BDD node 165:FORWARD
          nf_dev[15:0] = vector_table_1246614245376_160_get_value_param0;
        } else {
          // EP node  2373:Else
          // BDD node 149:dchain_allocate_new_index
          // EP node  3280:SendToController
          // BDD node 266:tofino_force_send_to_controller
          if (punt_allowed0) {
            fwd_op = fwd_op_t.FORWARD_TO_CPU;
            build_cpu_hdr(0);
            hdr.cpu.time = meta.time;
            hdr.cpu.cached_insert_success0 = cached_insert_success0;
            hdr.cpu.f32_0 = hdr.recirc.f32_0;
            hdr.cpu.dev = meta.dev;
          } else {
            fwd_op = fwd_op_t.DROP;
          }
        }
      }

    } else {
      // EP node  0:Ignore
      // BDD node 134:expire_items_single_map
      // EP node  4:Ignore
      // BDD node 135:cms_periodic_cleanup
      // EP node  11:ParserExtraction
      // BDD node 136:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  24:ParserCondition
        // BDD node 137:if
        if (meta.pc_137 == 1) {
          // EP node  25:Then
          // BDD node 137:if
          // EP node  39:ParserExtraction
          // BDD node 138:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  69:ParserCondition
            // BDD node 139:if
            if (meta.pc_139 == 1) {
              // EP node  70:Then
              // BDD node 139:if
              // EP node  103:ParserExtraction
              // BDD node 140:packet_borrow_next_chunk
              if(hdr.hdr2.isValid()) {
                // EP node  174:VectorTableLookup
                // BDD node 141:vector_borrow
                meta.key_32b_0 = meta.dev;
                vector_table_1248761733120_141.apply();
                // EP node  226:Ignore
                // BDD node 142:vector_return
                // EP node  295:If
                // BDD node 143:if
                if ((32w0x00000000) == (vector_table_1248761733120_141_get_value_param0)){
                  // EP node  296:Then
                  // BDD node 143:if
                  // EP node  620:FCFSCachedSetRead
                  // BDD node 144:map_get
                  meta.fcfs_cs_1249835474944_key_32b_0 = hdr.hdr1.data3;
                  meta.fcfs_cs_1249835474944_key_32b_1 = hdr.hdr1.data4;
                  meta.fcfs_cs_1249835474944_key_32b_2 = hdr.hdr2.data0;
                  meta.hit0 = fcfs_cs_1249835474944_table_144.apply().hit;
                  fcfs_cs_1249835474944_hash_144_calc();
                  bool fcfs_cs_is_alive0 = fcfs_cs_1249835474944_reg_liveness_query_timestamp.execute(fcfs_cs_1249835474944_hash_144_value);
                  if (!meta.hit0 && fcfs_cs_is_alive0) {
                    fcfs_cs_1249835474944_check_key_0_144();
                    fcfs_cs_1249835474944_check_key_1_144();
                    fcfs_cs_1249835474944_check_key_2_144();
                    if (match_counter0 == 3) {
                      meta.hit0 = true;
                    }
                  }
                  // EP node  984:If
                  // BDD node 145:if
                  if (!meta.hit0){
                    // EP node  985:Then
                    // BDD node 145:if
                    // EP node  2086:CMSIncAndQuery
                    // BDD node 146:cms_increment
                    meta.key_64b_0 = (hdr.hdr1.data3 ++ hdr.hdr1.data4);
                    cms_1251982962688_hash_0_2086_calc_2086();
                    cms_1251982962688_hash_1_2086_calc_2086();
                    cms_1251982962688_hash_2_2086_calc_2086();
                    cms_1251982962688_hash_3_2086_calc_2086();
                    cms_1251982962688_row_0_inc_and_read_execute();
                    cms_1251982962688_row_1_inc_and_read_execute();
                    cms_1251982962688_row_2_inc_and_read_execute();
                    cms_1251982962688_row_3_inc_and_read_execute();
                    bit<32> cms_1251982962688_min0 = cms_1251982962688_row_0_inc_and_read_value;
                    cms_1251982962688_min0 = min(cms_1251982962688_min0, cms_1251982962688_row_1_inc_and_read_value);
                    cms_1251982962688_min0 = min(cms_1251982962688_min0, cms_1251982962688_row_2_inc_and_read_value);
                    cms_1251982962688_min0 = min(cms_1251982962688_min0, cms_1251982962688_row_3_inc_and_read_value);
                    // EP node  2212:If
                    // BDD node 148:if
                    if ((cms_1251982962688_min0) <= (32w0x0001ffff)){
                      // EP node  2213:Then
                      // BDD node 148:if
                      // EP node  2288:Recirculate
                      // BDD node 149:dchain_allocate_new_index
                      fwd_op = fwd_op_t.RECIRCULATE;
                      build_recirc_hdr(0);
                      hdr.recirc.f32_0 = cms_1251982962688_min0;
                    } else {
                      // EP node  2214:Else
                      // BDD node 148:if
                      // EP node  4836:Drop
                      // BDD node 169:DROP
                      fwd_op = fwd_op_t.DROP;
                    }
                  } else {
                    // EP node  986:Else
                    // BDD node 145:if
                    // EP node  1431:Ignore
                    // BDD node 170:dchain_rejuvenate_index
                    // EP node  1517:VectorTableLookup
                    // BDD node 171:vector_borrow
                    meta.key_32b_0 = meta.dev;
                    vector_table_1246614245376_171.apply();
                    // EP node  1632:Ignore
                    // BDD node 172:vector_return
                    // EP node  2029:Forward
                    // BDD node 176:FORWARD
                    nf_dev[15:0] = vector_table_1246614245376_171_get_value_param0;
                  }
                } else {
                  // EP node  297:Else
                  // BDD node 143:if
                  // EP node  903:VectorTableLookup
                  // BDD node 177:vector_borrow
                  meta.key_32b_0 = meta.dev;
                  vector_table_1246614245376_177.apply();
                  // EP node  1058:Ignore
                  // BDD node 178:vector_return
                  // EP node  1383:Forward
                  // BDD node 182:FORWARD
                  nf_dev[15:0] = vector_table_1246614245376_177_get_value_param0;
                }
              }
            } else {
              // EP node  71:Else
              // BDD node 139:if
              // EP node  4500:ParserReject
              // BDD node 185:DROP
            }
          }
        } else {
          // EP node  26:Else
          // BDD node 137:if
          // EP node  3979:ParserReject
          // BDD node 187:DROP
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
