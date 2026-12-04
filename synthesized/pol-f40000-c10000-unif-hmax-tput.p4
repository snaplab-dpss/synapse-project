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
  bit<16> data0;
  bit<16> data1;
  bit<32> data2;
  bit<8> data3;
  bit<8> data4;
  bit<16> data5;
  bit<32> data6;
  bit<32> data7;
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
  bit<16> ingress_port;
  bit<32> dev;
  bit<32> time;
  // What the forwarding table decided: 0 the packet stays on the switch (recirculated or
  // dropped), 1 it leaves, 2 it goes to the controller. The headers carrying data-plane state are
  // dropped on the strength of this, after the table and outside its actions, because a packet
  // that still has the egress ahead of it must keep them: the egress parser extracts them.
  bit<2> leaving;
  bit<32> key_32b_0;
  bit<32> tb_140_key_32b_0;
  bit<8> tb_140_color;
  bool is_tracing0;
  bit<32> op_and_188_a_out;
  bit<32> op_and_188_out;
  bit<32> hdr_val0;
  bit<16> pkt_len;
  bit<1> pc_133;
  bit<1> pc_135;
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
    meta.pc_133 = 0;
    meta.pc_135 = 0;
    pkt.extract(hdr.hdr0);
    transition parser_133;
  }
  state parser_133 {
    transition parser_133_0;
  }
  state parser_133_0 {
    transition select (hdr.hdr0.data3) {
      16w0x0800: parser_134;
      default: parser_187;
    }
  }
  state parser_134 {
    meta.pc_133 = 1;
    pkt.extract(hdr.hdr1);
    udp_checksum.subtract({hdr.hdr1.data6, hdr.hdr1.data7});
    tcp_checksum.subtract({hdr.hdr1.data6, hdr.hdr1.data7});
    transition parser_135;
  }
  state parser_187 {
    transition reject;
  }
  state parser_135 {
    transition parser_135_0;
  }
  state parser_135_0 {
    transition select (hdr.hdr1.data4) {
      8w0x06: parser_136;
      8w0x11: parser_136;
      default: parser_185;
    }
  }
  state parser_136 {
    meta.pc_135 = 1;
    pkt.extract(hdr.hdr2);
    udp_checksum.subtract({hdr.hdr2.data0});
    tcp_checksum.subtract({hdr.hdr2.data0});
    transition select (hdr.hdr1.data4[7:0]) {
      8w0x06: parser_136_tcp_rest;
      8w0x11: parser_136_udp_rest;
      default: parser_181;
    }
  }
  state parser_136_udp_rest {
    pkt.extract(hdr.hdr2_udp_rest);
    udp_checksum.subtract({hdr.hdr2_udp_rest.csum});
    udp_checksum.subtract_all_and_deposit(meta.udp_residual);
    transition parser_181;
  }
  state parser_136_tcp_rest {
    pkt.extract(hdr.hdr2_tcp_rest);
    tcp_checksum.subtract({hdr.hdr2_tcp_rest.csum});
    tcp_checksum.subtract_all_and_deposit(meta.tcp_residual);
    transition parser_181;
  }
  state parser_185 {
    transition reject;
  }
  state parser_181 {
    transition accept;
  }

}


@pa_solitary("ingress", "meta.pc_133")
@pa_solitary("ingress", "meta.pc_135")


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

  bit<32> vector_table_1247687987200_137_get_value_param0 = 32w0;
  action vector_table_1247687987200_137_get_value(bit<32> _vector_table_1247687987200_137_get_value_param0) {
    vector_table_1247687987200_137_get_value_param0 = _vector_table_1247687987200_137_get_value_param0;
  }

  table vector_table_1247687987200_137 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1247687987200_137_get_value;
    }
    size = 36;
  }

  DirectMeter(MeterType_t.BYTES) tb_140_meter;

  action tb_140_execute() {
    meta.tb_140_color = tb_140_meter.execute(adjust_byte_count = 32w4);
  }

  table tb_140 {
    key = {
      meta.tb_140_key_32b_0: exact;
    }
    actions = {
      tb_140_execute;
    }
    meters = tb_140_meter;
    idle_timeout = true;
    size = 65536;
  }

  bit<16> vector_table_1251982962688_159_get_value_param0 = 16w0;
  action vector_table_1251982962688_159_get_value(bit<16> _vector_table_1251982962688_159_get_value_param0) {
    vector_table_1251982962688_159_get_value_param0 = _vector_table_1251982962688_159_get_value_param0;
  }

  table vector_table_1251982962688_159 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1251982962688_159_get_value;
    }
    size = 36;
  }

  action compute_op_and_188_a() {
    meta.op_and_188_a_out = (bit<32>)(hdr.hdr1.data0[7:0]);
  }

  action compute_op_and_188() {
    meta.op_and_188_out = meta.op_and_188_a_out & 32w0x00000003;
  }

  action hdr_val0_calc() { meta.hdr_val0 = (meta.op_and_188_out) | (32w0x00000020); }

  action rewrite_162() {
  }
  bit<16> vector_table_1251982962688_167_get_value_param0 = 16w0;
  action vector_table_1251982962688_167_get_value(bit<16> _vector_table_1251982962688_167_get_value_param0) {
    vector_table_1251982962688_167_get_value_param0 = _vector_table_1251982962688_167_get_value_param0;
  }

  table vector_table_1251982962688_167 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1251982962688_167_get_value;
    }
    size = 36;
  }

  bit<16> vector_table_1251982962688_175_get_value_param0 = 16w0;
  action vector_table_1251982962688_175_get_value(bit<16> _vector_table_1251982962688_175_get_value_param0) {
    vector_table_1251982962688_175_get_value_param0 = _vector_table_1251982962688_175_get_value_param0;
  }

  table vector_table_1251982962688_175 {
    key = {
      meta.key_32b_0: exact;
    }
    actions = {
      vector_table_1251982962688_175_get_value;
    }
    size = 36;
  }


  apply {
    meta.pkt_len = 0;
    if (hdr.hdr1.isValid()) {
      meta.pkt_len = hdr.hdr1.data1[15:0] + 14;
    }
    meta.redo_checksum = 0;

    ingress_port_to_nf_dev.apply();

    if (hdr.cpu.isValid() && hdr.cpu.trigger_dataplane_execution == 0) {
      nf_dev[15:0] = hdr.cpu.egress_dev;
    } else if (hdr.recirc.isValid() && !hdr.cuckoo.isValid()) {

    } else {
      // EP node  0:Ignore
      // BDD node 131:tb_expire
      // EP node  4:ParserExtraction
      // BDD node 132:packet_borrow_next_chunk
      if(hdr.hdr0.isValid()) {
        // EP node  13:ParserCondition
        // BDD node 133:if
        if (meta.pc_133 == 1) {
          // EP node  14:Then
          // BDD node 133:if
          // EP node  26:ParserExtraction
          // BDD node 134:packet_borrow_next_chunk
          if(hdr.hdr1.isValid()) {
            // EP node  58:ParserCondition
            // BDD node 135:if
            if (meta.pc_135 == 1) {
              // EP node  59:Then
              // BDD node 135:if
              // EP node  98:ParserExtraction
              // BDD node 136:packet_borrow_next_chunk
              if(hdr.hdr2.isValid()) {
                // EP node  163:VectorTableLookup
                // BDD node 137:vector_borrow
                meta.key_32b_0 = meta.dev;
                vector_table_1247687987200_137.apply();
                // EP node  211:Ignore
                // BDD node 138:vector_return
                // EP node  275:If
                // BDD node 139:if
                if ((32w0x00000000) == (vector_table_1247687987200_137_get_value_param0)){
                  // EP node  276:Then
                  // BDD node 139:if
                  // EP node  325:MeterUpdate
                  // BDD node 140:tb_is_tracing
                  meta.tb_140_key_32b_0 = hdr.hdr1.data7;
                  meta.tb_140_color = 0;
                  meta.is_tracing0 = tb_140.apply().hit;
                  bit<32> index0 = 0;
                  bool pass0 = meta.tb_140_color != 3;
                  // EP node  510:If
                  // BDD node 141:if
                  if (!meta.is_tracing0){
                    // EP node  511:Then
                    // BDD node 141:if
                    // EP node  2136:SendToController
                    // BDD node 142:tb_trace
                    fwd_op = fwd_op_t.FORWARD_TO_CPU;
                    build_cpu_hdr(0);
                    hdr.cpu.time = meta.time;
                    hdr.cpu.dev = meta.dev;
                  } else {
                    // EP node  512:Else
                    // BDD node 141:if
                    // EP node  1140:If
                    // BDD node 157:if
                    if (!pass0){
                      // EP node  1141:Then
                      // BDD node 157:if
                      // EP node  2727:ChecksumUpdate
                      // BDD node 158:nf_set_rte_ipv4_udptcp_checksum
                      // EP node  3266:VectorTableLookup
                      // BDD node 159:vector_borrow
                      meta.key_32b_0 = meta.dev;
                      vector_table_1251982962688_159.apply();
                      // EP node  3661:Ignore
                      // BDD node 160:vector_return
                      // EP node  4250:ArithmeticOp
                      // BDD node 188:op_and
                      compute_op_and_188_a();
                      compute_op_and_188();
                      // EP node  4494:ModifyHeader
                      // BDD node 162:packet_return_chunk
                      hdr_val0_calc();
                      rewrite_162();
                      @in_hash { hdr.hdr1.data0 = hdr.hdr1.data0[15:8] ++ meta.hdr_val0[7:0]; }
                      // EP node  4990:If
                      // BDD node 164:if
                      if ((meta.dev[15:0]) != (vector_table_1251982962688_159_get_value_param0)){
                        // EP node  4991:Then
                        // BDD node 164:if
                        // EP node  5189:Forward
                        // BDD node 165:FORWARD
                        meta.redo_checksum = 1;
                        meta.l4_len = 16w4;
                        nf_dev[15:0] = vector_table_1251982962688_159_get_value_param0;
                      } else {
                        // EP node  4992:Else
                        // BDD node 164:if
                        // EP node  5313:Drop
                        // BDD node 166:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    } else {
                      // EP node  1142:Else
                      // BDD node 157:if
                      // EP node  1211:VectorTableLookup
                      // BDD node 167:vector_borrow
                      meta.key_32b_0 = meta.dev;
                      vector_table_1251982962688_167.apply();
                      // EP node  1346:Ignore
                      // BDD node 168:vector_return
                      // EP node  1935:If
                      // BDD node 172:if
                      if ((meta.dev[15:0]) != (vector_table_1251982962688_167_get_value_param0)){
                        // EP node  1936:Then
                        // BDD node 172:if
                        // EP node  2053:Forward
                        // BDD node 173:FORWARD
                        nf_dev[15:0] = vector_table_1251982962688_167_get_value_param0;
                      } else {
                        // EP node  1937:Else
                        // BDD node 172:if
                        // EP node  2896:Drop
                        // BDD node 174:DROP
                        fwd_op = fwd_op_t.DROP;
                      }
                    }
                  }
                } else {
                  // EP node  277:Else
                  // BDD node 139:if
                  // EP node  416:VectorTableLookup
                  // BDD node 175:vector_borrow
                  meta.key_32b_0 = meta.dev;
                  vector_table_1251982962688_175.apply();
                  // EP node  581:Ignore
                  // BDD node 176:vector_return
                  // EP node  981:If
                  // BDD node 180:if
                  if ((meta.dev[15:0]) != (vector_table_1251982962688_175_get_value_param0)){
                    // EP node  982:Then
                    // BDD node 180:if
                    // EP node  1063:Forward
                    // BDD node 181:FORWARD
                    nf_dev[15:0] = vector_table_1251982962688_175_get_value_param0;
                  } else {
                    // EP node  983:Else
                    // BDD node 180:if
                    // EP node  2529:Drop
                    // BDD node 182:DROP
                    fwd_op = fwd_op_t.DROP;
                  }
                }
              }
            } else {
              // EP node  60:Else
              // BDD node 135:if
              // EP node  3496:ParserReject
              // BDD node 185:DROP
            }
          }
        } else {
          // EP node  15:Else
          // BDD node 133:if
          // EP node  3000:ParserReject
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
  Checksum() ipv4_checksum;
  Checksum() udp_checksum;
  Checksum() tcp_checksum;

  apply {
    if (hdr.hdr1.isValid()) {
      hdr.hdr1.data5 = ipv4_checksum.update({hdr.hdr1.data0, hdr.hdr1.data1, hdr.hdr1.data2, hdr.hdr1.data3, hdr.hdr1.data4, hdr.hdr1.data6, hdr.hdr1.data7});
      if (hdr.hdr2_udp_rest.isValid()) {
        hdr.hdr2_udp_rest.csum = udp_checksum.update({hdr.hdr1.data6, hdr.hdr1.data7, hdr.hdr2.data0, meta.udp_residual});
      }
      if (hdr.hdr2_tcp_rest.isValid()) {
        hdr.hdr2_tcp_rest.csum = tcp_checksum.update({hdr.hdr1.data6, hdr.hdr1.data7, hdr.hdr2.data0, meta.tcp_residual});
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
