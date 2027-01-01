#include <sycon/sycon.h>
#include <sycon/libnf.h>

using namespace sycon;

struct state_t : public nf_state_t {
  IngressPortToNFDev ingress_port_to_nf_dev;
  ForwardingTbl forwarding_tbl;
  VectorRegister vector_register_1249835474944;
  VectorRegister vector_register_1247687987200;
  VectorRegister vector_register_1251982962688;

  state_t()
    : ingress_port_to_nf_dev(),
      forwarding_tbl(),
      vector_register_1249835474944("vector_register_1249835474944",{"Ingress.vector_register_1249835474944_0",}, periodic_clear_t{1000LL, 2}),
      vector_register_1247687987200("vector_register_1247687987200",{"Ingress.vector_register_1247687987200_0",}, periodic_clear_t{1000LL, 0}),
      vector_register_1251982962688("vector_register_1251982962688",{"Ingress.vector_register_1251982962688_0",}, periodic_clear_t{1000LL, 1})
    {}
};

state_t *state = nullptr;

void sycon::nf_init() {
  nf_state = std::make_unique<state_t>();
  state    = dynamic_cast<state_t *>(nf_state.get());
  
  state->ingress_port_to_nf_dev.add_recirc_entry(6);
  state->ingress_port_to_nf_dev.add_recirc_entry(128);
  state->ingress_port_to_nf_dev.add_recirc_entry(256);
  state->ingress_port_to_nf_dev.add_recirc_entry(384);
  state->ingress_port_to_nf_dev.add_cpu_entry(asic_get_cpu_port());

  state->forwarding_tbl.add_fwd_to_cpu_entry();
  state->forwarding_tbl.add_recirc_entry(6);
  state->forwarding_tbl.add_recirc_entry(128);
  state->forwarding_tbl.add_recirc_entry(256);
  state->forwarding_tbl.add_recirc_entry(384);
  state->forwarding_tbl.add_drop_entry();

  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(3), 2);
  state->forwarding_tbl.add_fwd_nf_dev_entry(2, asic_get_dev_port(3));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(4), 3);
  state->forwarding_tbl.add_fwd_nf_dev_entry(3, asic_get_dev_port(4));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(5), 4);
  state->forwarding_tbl.add_fwd_nf_dev_entry(4, asic_get_dev_port(5));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(6), 5);
  state->forwarding_tbl.add_fwd_nf_dev_entry(5, asic_get_dev_port(6));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(7), 6);
  state->forwarding_tbl.add_fwd_nf_dev_entry(6, asic_get_dev_port(7));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(8), 7);
  state->forwarding_tbl.add_fwd_nf_dev_entry(7, asic_get_dev_port(8));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(9), 8);
  state->forwarding_tbl.add_fwd_nf_dev_entry(8, asic_get_dev_port(9));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(10), 9);
  state->forwarding_tbl.add_fwd_nf_dev_entry(9, asic_get_dev_port(10));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(11), 10);
  state->forwarding_tbl.add_fwd_nf_dev_entry(10, asic_get_dev_port(11));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(12), 11);
  state->forwarding_tbl.add_fwd_nf_dev_entry(11, asic_get_dev_port(12));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(13), 12);
  state->forwarding_tbl.add_fwd_nf_dev_entry(12, asic_get_dev_port(13));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(14), 13);
  state->forwarding_tbl.add_fwd_nf_dev_entry(13, asic_get_dev_port(14));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(15), 14);
  state->forwarding_tbl.add_fwd_nf_dev_entry(14, asic_get_dev_port(15));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(16), 15);
  state->forwarding_tbl.add_fwd_nf_dev_entry(15, asic_get_dev_port(16));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(17), 16);
  state->forwarding_tbl.add_fwd_nf_dev_entry(16, asic_get_dev_port(17));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(18), 17);
  state->forwarding_tbl.add_fwd_nf_dev_entry(17, asic_get_dev_port(18));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(19), 18);
  state->forwarding_tbl.add_fwd_nf_dev_entry(18, asic_get_dev_port(19));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(20), 19);
  state->forwarding_tbl.add_fwd_nf_dev_entry(19, asic_get_dev_port(20));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(21), 20);
  state->forwarding_tbl.add_fwd_nf_dev_entry(20, asic_get_dev_port(21));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(22), 21);
  state->forwarding_tbl.add_fwd_nf_dev_entry(21, asic_get_dev_port(22));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(23), 22);
  state->forwarding_tbl.add_fwd_nf_dev_entry(22, asic_get_dev_port(23));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(24), 23);
  state->forwarding_tbl.add_fwd_nf_dev_entry(23, asic_get_dev_port(24));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(25), 24);
  state->forwarding_tbl.add_fwd_nf_dev_entry(24, asic_get_dev_port(25));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(26), 25);
  state->forwarding_tbl.add_fwd_nf_dev_entry(25, asic_get_dev_port(26));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(27), 26);
  state->forwarding_tbl.add_fwd_nf_dev_entry(26, asic_get_dev_port(27));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(28), 27);
  state->forwarding_tbl.add_fwd_nf_dev_entry(27, asic_get_dev_port(28));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(29), 28);
  state->forwarding_tbl.add_fwd_nf_dev_entry(28, asic_get_dev_port(29));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(30), 29);
  state->forwarding_tbl.add_fwd_nf_dev_entry(29, asic_get_dev_port(30));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(31), 30);
  state->forwarding_tbl.add_fwd_nf_dev_entry(30, asic_get_dev_port(31));
  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(32), 31);
  state->forwarding_tbl.add_fwd_nf_dev_entry(31, asic_get_dev_port(32));
  // BDD node 0:vector_allocate(elem_size:(w32 4), capacity:(w32 64), vector_out:(w64 1241782419456)[(w64 0) -> (w64 1249835474944)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 1:vector_allocate(elem_size:(w32 4), capacity:(w32 1), vector_out:(w64 1241782419464)[(w64 0) -> (w64 1247687987200)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 2:vector_allocate(elem_size:(w32 4), capacity:(w32 1), vector_out:(w64 1241782419472)[(w64 0) -> (w64 1251982962688)])
  // Module DataplaneVectorRegisterAllocate

}

void sycon::nf_exit() {

}

void sycon::nf_args(CLI::App &app) {

}

void sycon::nf_user_signal_handler() {

}

struct cpu_hdr_extra_t {
  u8 align_0[3];
  u32 time; // The switch's clock at the hand-off, ingress_mac_tstamp[47:16].
  u32 first_set_bit__10;
  u32 vector_data__11;
  u32 DEVICE;
  u32 min__14;
  u32 quotient__19;
  u32 vector_data__20;
  u32 hash__9;

} __attribute__((packed));

nf_process_result_t sycon::nf_process(time_ns_t now, u8 *pkt, u16 size) {
  nf_process_result_t result;
  result.forward = true;
  bool trigger_update_ipv4_tcpudp_checksums = false;
  void* l3_hdr = nullptr;
  void* l4_hdr = nullptr;

  cpu_hdr_t *cpu_hdr = packet_consume<cpu_hdr_t>(pkt);
  cpu_hdr_extra_t *cpu_hdr_extra = packet_consume<cpu_hdr_extra_t>(pkt);
  LOG_DEBUG("[t=%lu] New packet (size=%u, code_path=%d)\n", now, size, bswap16(cpu_hdr->code_path));

  // The packet as the NF sees it: without the cpu headers the data plane put in front of it.
  const u16 pkt_len = static_cast<u16>(size - packet_consumed);

  cpu_hdr->egress_dev = 0;
  cpu_hdr->trigger_dataplane_execution = 0;

  now = ((time_ns_t)bswap32(cpu_hdr_extra->time)) << 16;


  if (bswap16(cpu_hdr->code_path) == 1) {
    // EP node  5617
    // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
    u8* hdr_0 = packet_consume(pkt, 14);
    // EP node  5618
    // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
    u8* hdr_1 = packet_consume(pkt, 20);
    // EP node  5619
    // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
    if ((bswap32(cpu_hdr_extra->first_set_bit__10)) <= (bswap32(cpu_hdr_extra->vector_data__11))) {
      // EP node  5620
      // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
      // EP node  5623
      // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
      buffer_t vector_register_1251982962688_cell_0;
      state->vector_register_1251982962688.get(0, vector_register_1251982962688_cell_0);
      u32 value_0 = vector_register_1251982962688_cell_0.get(0, 4);
      // EP node  5624
      // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
      if ((0) != (bswap32(cpu_hdr_extra->min__14))) {
        // EP node  5625
        // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
        // EP node  5627
        // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
        result.abort_transaction = true;
        cpu_hdr->trigger_dataplane_execution = 1;
        return result;
      } else {
        // EP node  5626
        // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
        // EP node  11309
        // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
        buffer_t vector_register_1251982962688_value_0(4);
        vector_register_1251982962688_value_0.set(0, 4, (1) + (value_0));
        state->vector_register_1251982962688.put(0, vector_register_1251982962688_value_0);
        // EP node  11619
        // BDD node 36:if ((Ult (ReadLSB w32 (w32 0) quotient__19) (w32 160))
        if ((bswap32(cpu_hdr_extra->quotient__19)) < (160)) {
          // EP node  11620
          // BDD node 36:if ((Ult (ReadLSB w32 (w32 0) quotient__19) (w32 160))
          // EP node  12048
          // BDD node 37:if ((Ult (Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20)) (w32 64))
          if (((1) + (value_0)) < (64)) {
            // EP node  12049
            // BDD node 37:if ((Ult (Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20)) (w32 64))
            // EP node  12495
            // BDD node 38:ln(x:(Sub w32 (w32 63) (ReadLSB w32 (w32 0) vector_data__20)), scale:(w32 64))
            u32 logarithm_0 = libnf::ln((63) - (value_0), 64);
            // EP node  13303
            // BDD node 40:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Extract w8 24 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__38))) (Concat w72 (Extract w8 16 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__38))) (Concat w64 (Extract w8 8 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__38))) (Concat w56 (Extract w8 0 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__38))) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_0_13303_b6 = (u8)(((266) - (logarithm_0)));
            const u8 hdr_0_13303_b7 = (u8)(((266) - (logarithm_0))>>8);
            const u8 hdr_0_13303_b8 = (u8)(((266) - (logarithm_0))>>16);
            const u8 hdr_0_13303_b9 = (u8)(((266) - (logarithm_0))>>24);
            const u8 hdr_0_13303_b10 = 0;
            const u8 hdr_0_13303_b11 = 0;
            hdr_0[6] = hdr_0_13303_b6;
            hdr_0[7] = hdr_0_13303_b7;
            hdr_0[8] = hdr_0_13303_b8;
            hdr_0[9] = hdr_0_13303_b9;
            hdr_0[10] = hdr_0_13303_b10;
            hdr_0[11] = hdr_0_13303_b11;
            // EP node  13542
            // BDD node 41:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          } else {
            // EP node  12050
            // BDD node 37:if ((Ult (Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20)) (w32 64))
            // EP node  13068
            // BDD node 43:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Read w8 (w32 3) quotient__19) (Concat w72 (Read w8 (w32 2) quotient__19) (Concat w64 (Read w8 (w32 1) quotient__19) (Concat w56 (Read w8 (w32 0) quotient__19) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_0_13068_b6 = bswap32(cpu_hdr_extra->quotient__19) & 0xffull;
            const u8 hdr_0_13068_b7 = (bswap32(cpu_hdr_extra->quotient__19)>>8) & 0xffull;
            const u8 hdr_0_13068_b8 = (bswap32(cpu_hdr_extra->quotient__19)>>16) & 0xffull;
            const u8 hdr_0_13068_b9 = (bswap32(cpu_hdr_extra->quotient__19)>>24) & 0xffull;
            const u8 hdr_0_13068_b10 = 0;
            const u8 hdr_0_13068_b11 = 0;
            hdr_0[6] = hdr_0_13068_b6;
            hdr_0[7] = hdr_0_13068_b7;
            hdr_0[8] = hdr_0_13068_b8;
            hdr_0[9] = hdr_0_13068_b9;
            hdr_0[10] = hdr_0_13068_b10;
            hdr_0[11] = hdr_0_13068_b11;
            // EP node  13422
            // BDD node 44:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          }
        } else {
          // EP node  11621
          // BDD node 36:if ((Ult (ReadLSB w32 (w32 0) quotient__19) (w32 160))
          // EP node  12837
          // BDD node 46:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Read w8 (w32 3) quotient__19) (Concat w72 (Read w8 (w32 2) quotient__19) (Concat w64 (Read w8 (w32 1) quotient__19) (Concat w56 (Read w8 (w32 0) quotient__19) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
          const u8 hdr_0_12837_b6 = bswap32(cpu_hdr_extra->quotient__19) & 0xffull;
          const u8 hdr_0_12837_b7 = (bswap32(cpu_hdr_extra->quotient__19)>>8) & 0xffull;
          const u8 hdr_0_12837_b8 = (bswap32(cpu_hdr_extra->quotient__19)>>16) & 0xffull;
          const u8 hdr_0_12837_b9 = (bswap32(cpu_hdr_extra->quotient__19)>>24) & 0xffull;
          const u8 hdr_0_12837_b10 = 0;
          const u8 hdr_0_12837_b11 = 0;
          hdr_0[6] = hdr_0_12837_b6;
          hdr_0[7] = hdr_0_12837_b7;
          hdr_0[8] = hdr_0_12837_b8;
          hdr_0[9] = hdr_0_12837_b9;
          hdr_0[10] = hdr_0_12837_b10;
          hdr_0[11] = hdr_0_12837_b11;
          // EP node  13185
          // BDD node 47:FORWARD
          cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
        }
      }
    } else {
      // EP node  5621
      // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
      // EP node  5622
      // BDD node 35:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__20))])
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    }
  }
  else if (bswap16(cpu_hdr->code_path) == 0) {
    // EP node  5311
    // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
    u8* hdr_2 = packet_consume(pkt, 14);
    // EP node  5312
    // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
    u8* hdr_3 = packet_consume(pkt, 20);
    // EP node  5313
    // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
    buffer_t vector_register_1249835474944_cell_0;
    state->vector_register_1249835474944.get((bswap32(cpu_hdr_extra->hash__9)) >> (26), vector_register_1249835474944_cell_0);
    u32 value_1 = vector_register_1249835474944_cell_0.get(0, 4);
    // EP node  5314
    // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
    if ((bswap32(cpu_hdr_extra->first_set_bit__10)) <= (value_1)) {
      // EP node  5315
      // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
      // EP node  5317
      // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    } else {
      // EP node  5316
      // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
      // EP node  6859
      // BDD node 48:vector_return(vector:(w64 1249835474944), index:(LShr w32 (ReadLSB w32 (w32 0) hash__9) (w32 26)), value:(w64 1239634935808)[(ReadLSB w32 (w32 0) first_set_bit__10)])
      buffer_t vector_register_1249835474944_value_0(4);
      vector_register_1249835474944_value_0.set(0, 4, bswap32(cpu_hdr_extra->first_set_bit__10));
      state->vector_register_1249835474944.put((bswap32(cpu_hdr_extra->hash__9)) >> (26), vector_register_1249835474944_value_0);
      // EP node  7058
      // BDD node 49:min(a:(ReadLSB w32 (w32 0) first_set_bit__10), b:(ReadLSB w32 (w32 0) vector_data__11))
      u32 minimum_0 = libnf::min(bswap32(cpu_hdr_extra->first_set_bit__10), value_1);
      // EP node  7326
      // BDD node 50:power_of_two(exponent:(Sub w32 (w32 20) (ReadLSB w32 (w32 0) min__49)))
      u32 power_0 = libnf::power_of_two((20) - (minimum_0));
      // EP node  7530
      // BDD node 51:power_of_two(exponent:(Sub w32 (w32 20) (ReadLSB w32 (w32 0) first_set_bit__10)))
      u32 power_1 = libnf::power_of_two((20) - (bswap32(cpu_hdr_extra->first_set_bit__10)));
      // EP node  7737
      // BDD node 52:vector_borrow(vector:(w64 1247687987200), index:(w32 0), val_out:(w64 1649863032832)[ -> (w64 1240167612416)])
      buffer_t vector_register_1247687987200_cell_0;
      state->vector_register_1247687987200.get(0, vector_register_1247687987200_cell_0);
      u32 value_2 = vector_register_1247687987200_cell_0.get(0, 4);
      // EP node  7877
      // BDD node 87:op_sub(a:(ReadLSB w32 (w32 0) power_of_two__50), b:(ReadLSB w32 (w32 0) power_of_two__51))
      u32 unrolled_0 = (power_0) - (power_1);
      // EP node  8161
      // BDD node 53:vector_return(vector:(w64 1247687987200), index:(w32 0), value:(w64 1240167612416)[(Add w32 (ReadLSB w32 (w32 0) vector_data__52) (ReadLSB w32 (w32 0) unrolled__2))])
      buffer_t vector_register_1247687987200_value_0(4);
      vector_register_1247687987200_value_0.set(0, 4, (value_2) + (unrolled_0));
      state->vector_register_1247687987200.put(0, vector_register_1247687987200_value_0);
      // EP node  8234
      // BDD node 88:op_add(a:(ReadLSB w32 (w32 0) vector_data__52), b:(ReadLSB w32 (w32 0) unrolled__2))
      u32 unrolled_1 = (value_2) + (unrolled_0);
      // EP node  8380
      // BDD node 54:divide(numerator:(w32 3046596202), denominator:(Sub w32 (w32 67108864) (ReadLSB w32 (w32 0) unrolled__3)))
      u32 quotient_0 = libnf::divide(3046596202LL, (67108864) - (unrolled_1));
      // EP node  8454
      // BDD node 55:vector_borrow(vector:(w64 1251982962688), index:(w32 0), val_out:(w64 1650014027776)[ -> (w64 1240169709568)])
      buffer_t vector_register_1251982962688_cell_1;
      state->vector_register_1251982962688.get(0, vector_register_1251982962688_cell_1);
      u32 value_3 = vector_register_1251982962688_cell_1.get(0, 4);
      // EP node  8679
      // BDD node 56:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) min__49)))
      if ((0) != (minimum_0)) {
        // EP node  8680
        // BDD node 56:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) min__49)))
        // EP node  8835
        // BDD node 57:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(ReadLSB w32 (w32 0) vector_data__55)])
        // EP node  8993
        // BDD node 58:if ((Ult (ReadLSB w32 (w32 0) quotient__54) (w32 160))
        if ((quotient_0) < (160)) {
          // EP node  8994
          // BDD node 58:if ((Ult (ReadLSB w32 (w32 0) quotient__54) (w32 160))
          // EP node  10310
          // BDD node 59:if ((Ult (ReadLSB w32 (w32 0) vector_data__55) (w32 64))
          if ((value_3) < (64)) {
            // EP node  10311
            // BDD node 59:if ((Ult (ReadLSB w32 (w32 0) vector_data__55) (w32 64))
            // EP node  10407
            // BDD node 60:ln(x:(Sub w32 (w32 64) (ReadLSB w32 (w32 0) vector_data__55)), scale:(w32 64))
            u32 logarithm_1 = libnf::ln((64) - (value_3), 64);
            // EP node  10701
            // BDD node 62:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Extract w8 24 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__60))) (Concat w72 (Extract w8 16 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__60))) (Concat w64 (Extract w8 8 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__60))) (Concat w56 (Extract w8 0 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__60))) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_2_10701_b6 = (u8)(((266) - (logarithm_1)));
            const u8 hdr_2_10701_b7 = (u8)(((266) - (logarithm_1))>>8);
            const u8 hdr_2_10701_b8 = (u8)(((266) - (logarithm_1))>>16);
            const u8 hdr_2_10701_b9 = (u8)(((266) - (logarithm_1))>>24);
            const u8 hdr_2_10701_b10 = 0;
            const u8 hdr_2_10701_b11 = 0;
            hdr_2[6] = hdr_2_10701_b6;
            hdr_2[7] = hdr_2_10701_b7;
            hdr_2[8] = hdr_2_10701_b8;
            hdr_2[9] = hdr_2_10701_b9;
            hdr_2[10] = hdr_2_10701_b10;
            hdr_2[11] = hdr_2_10701_b11;
            // EP node  10801
            // BDD node 63:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          } else {
            // EP node  10312
            // BDD node 59:if ((Ult (ReadLSB w32 (w32 0) vector_data__55) (w32 64))
            // EP node  11939
            // BDD node 65:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Read w8 (w32 3) quotient__54) (Concat w72 (Read w8 (w32 2) quotient__54) (Concat w64 (Read w8 (w32 1) quotient__54) (Concat w56 (Read w8 (w32 0) quotient__54) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_2_11939_b6 = quotient_0 & 0xffull;
            const u8 hdr_2_11939_b7 = (quotient_0>>8) & 0xffull;
            const u8 hdr_2_11939_b8 = (quotient_0>>16) & 0xffull;
            const u8 hdr_2_11939_b9 = (quotient_0>>24) & 0xffull;
            const u8 hdr_2_11939_b10 = 0;
            const u8 hdr_2_11939_b11 = 0;
            hdr_2[6] = hdr_2_11939_b6;
            hdr_2[7] = hdr_2_11939_b7;
            hdr_2[8] = hdr_2_11939_b8;
            hdr_2[9] = hdr_2_11939_b9;
            hdr_2[10] = hdr_2_11939_b10;
            hdr_2[11] = hdr_2_11939_b11;
            // EP node  12494
            // BDD node 66:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          }
        } else {
          // EP node  8995
          // BDD node 58:if ((Ult (ReadLSB w32 (w32 0) quotient__54) (w32 160))
          // EP node  9239
          // BDD node 68:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Read w8 (w32 3) quotient__54) (Concat w72 (Read w8 (w32 2) quotient__54) (Concat w64 (Read w8 (w32 1) quotient__54) (Concat w56 (Read w8 (w32 0) quotient__54) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
          const u8 hdr_2_9239_b6 = quotient_0 & 0xffull;
          const u8 hdr_2_9239_b7 = (quotient_0>>8) & 0xffull;
          const u8 hdr_2_9239_b8 = (quotient_0>>16) & 0xffull;
          const u8 hdr_2_9239_b9 = (quotient_0>>24) & 0xffull;
          const u8 hdr_2_9239_b10 = 0;
          const u8 hdr_2_9239_b11 = 0;
          hdr_2[6] = hdr_2_9239_b6;
          hdr_2[7] = hdr_2_9239_b7;
          hdr_2[8] = hdr_2_9239_b8;
          hdr_2[9] = hdr_2_9239_b9;
          hdr_2[10] = hdr_2_9239_b10;
          hdr_2[11] = hdr_2_9239_b11;
          // EP node  9323
          // BDD node 69:FORWARD
          cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
        }
      } else {
        // EP node  8681
        // BDD node 56:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) min__49)))
        // EP node  9492
        // BDD node 70:vector_return(vector:(w64 1251982962688), index:(w32 0), value:(w64 1240169709568)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__55))])
        buffer_t vector_register_1251982962688_value_1(4);
        vector_register_1251982962688_value_1.set(0, 4, (1) + (value_3));
        state->vector_register_1251982962688.put(0, vector_register_1251982962688_value_1);
        // EP node  9578
        // BDD node 71:if ((Ult (ReadLSB w32 (w32 0) quotient__54) (w32 160))
        if ((quotient_0) < (160)) {
          // EP node  9579
          // BDD node 71:if ((Ult (ReadLSB w32 (w32 0) quotient__54) (w32 160))
          // EP node  9754
          // BDD node 72:if ((Ult (Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__55)) (w32 64))
          if (((1) + (value_3)) < (64)) {
            // EP node  9755
            // BDD node 72:if ((Ult (Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__55)) (w32 64))
            // EP node  9845
            // BDD node 73:ln(x:(Sub w32 (w32 63) (ReadLSB w32 (w32 0) vector_data__55)), scale:(w32 64))
            u32 logarithm_2 = libnf::ln((63) - (value_3), 64);
            // EP node  10121
            // BDD node 75:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Extract w8 24 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__73))) (Concat w72 (Extract w8 16 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__73))) (Concat w64 (Extract w8 8 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__73))) (Concat w56 (Extract w8 0 (Sub w32 (w32 266) (ReadLSB w32 (w32 0) ln__73))) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_2_10121_b6 = (u8)(((266) - (logarithm_2)));
            const u8 hdr_2_10121_b7 = (u8)(((266) - (logarithm_2))>>8);
            const u8 hdr_2_10121_b8 = (u8)(((266) - (logarithm_2))>>16);
            const u8 hdr_2_10121_b9 = (u8)(((266) - (logarithm_2))>>24);
            const u8 hdr_2_10121_b10 = 0;
            const u8 hdr_2_10121_b11 = 0;
            hdr_2[6] = hdr_2_10121_b6;
            hdr_2[7] = hdr_2_10121_b7;
            hdr_2[8] = hdr_2_10121_b8;
            hdr_2[9] = hdr_2_10121_b9;
            hdr_2[10] = hdr_2_10121_b10;
            hdr_2[11] = hdr_2_10121_b11;
            // EP node  10215
            // BDD node 76:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          } else {
            // EP node  9756
            // BDD node 72:if ((Ult (Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__55)) (w32 64))
            // EP node  11831
            // BDD node 78:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Read w8 (w32 3) quotient__54) (Concat w72 (Read w8 (w32 2) quotient__54) (Concat w64 (Read w8 (w32 1) quotient__54) (Concat w56 (Read w8 (w32 0) quotient__54) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_2_11831_b6 = quotient_0 & 0xffull;
            const u8 hdr_2_11831_b7 = (quotient_0>>8) & 0xffull;
            const u8 hdr_2_11831_b8 = (quotient_0>>16) & 0xffull;
            const u8 hdr_2_11831_b9 = (quotient_0>>24) & 0xffull;
            const u8 hdr_2_11831_b10 = 0;
            const u8 hdr_2_11831_b11 = 0;
            hdr_2[6] = hdr_2_11831_b6;
            hdr_2[7] = hdr_2_11831_b7;
            hdr_2[8] = hdr_2_11831_b8;
            hdr_2[9] = hdr_2_11831_b9;
            hdr_2[10] = hdr_2_11831_b10;
            hdr_2[11] = hdr_2_11831_b11;
            // EP node  12381
            // BDD node 79:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          }
        } else {
          // EP node  9580
          // BDD node 71:if ((Ult (ReadLSB w32 (w32 0) quotient__54) (w32 160))
          // EP node  11002
          // BDD node 81:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 0) (Concat w88 (w8 0) (Concat w80 (Read w8 (w32 3) quotient__54) (Concat w72 (Read w8 (w32 2) quotient__54) (Concat w64 (Read w8 (w32 1) quotient__54) (Concat w56 (Read w8 (w32 0) quotient__54) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
          const u8 hdr_2_11002_b6 = quotient_0 & 0xffull;
          const u8 hdr_2_11002_b7 = (quotient_0>>8) & 0xffull;
          const u8 hdr_2_11002_b8 = (quotient_0>>16) & 0xffull;
          const u8 hdr_2_11002_b9 = (quotient_0>>24) & 0xffull;
          const u8 hdr_2_11002_b10 = 0;
          const u8 hdr_2_11002_b11 = 0;
          hdr_2[6] = hdr_2_11002_b6;
          hdr_2[7] = hdr_2_11002_b7;
          hdr_2[8] = hdr_2_11002_b8;
          hdr_2[9] = hdr_2_11002_b9;
          hdr_2[10] = hdr_2_11002_b10;
          hdr_2[11] = hdr_2_11002_b11;
          // EP node  11104
          // BDD node 82:FORWARD
          cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
        }
      }
    }
  }


  if (trigger_update_ipv4_tcpudp_checksums) {
    update_ipv4_tcpudp_checksums(l3_hdr, l4_hdr);
  }

  return result;
}

int main(int argc, char **argv) { SYNAPSE_CONTROLLER_MAIN(argc, argv) }
