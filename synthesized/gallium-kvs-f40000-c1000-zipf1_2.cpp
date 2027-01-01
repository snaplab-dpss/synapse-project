#include <sycon/sycon.h>
#include <sycon/libnf.h>

using namespace sycon;

struct state_t : public nf_state_t {
  IngressPortToNFDev ingress_port_to_nf_dev;
  ForwardingTbl forwarding_tbl;
  GuardedMapTable guarded_map_table_1249835474944;
  VectorRegister vector_register_1251982962688;
  DchainTable dchain_table_1240708677632;

  state_t()
    : ingress_port_to_nf_dev(),
      forwarding_tbl(),
      guarded_map_table_1249835474944("guarded_map_table_1249835474944",{"Ingress.guarded_map_table_1249835474944_13",},"Ingress.guarded_map_table_1249835474944_guard", 1000LL),
      vector_register_1251982962688("vector_register_1251982962688",{"Ingress.vector_register_1251982962688_0",}),
      dchain_table_1240708677632("dchain_table_1240708677632",{"Ingress.dchain_table_1240708677632_38",}, 1000LL)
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

  state->ingress_port_to_nf_dev.add_entry(asic_get_dev_port(1), 0);
  state->forwarding_tbl.add_fwd_nf_dev_entry(0, asic_get_dev_port(1));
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
  // BDD node 0:map_allocate(capacity:(w32 8192), key_size:(w32 4), map_out:(w64 1242856161280)[(w64 0) -> (w64 1249835474944)])
  // Module DataplaneGuardedMapTableAllocate
  // BDD node 2:vector_allocate(elem_size:(w32 4), capacity:(w32 8192), vector_out:(w64 1242856161296)[(w64 0) -> (w64 1251982962688)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 3:dchain_allocate(index_range:(w32 8192), chain_out:(w64 1242856161304)[ -> (w64 1240708677632)])
  // Module DataplaneDchainTableAllocate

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
  u32 DEVICE;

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


  if (bswap16(cpu_hdr->code_path) == 0) {
    // EP node  11072
    // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_0 = packet_consume(pkt, 14);
    // EP node  11073
    // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_1 = packet_consume(pkt, 20);
    // EP node  11074
    // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_2 = packet_consume(pkt, 8);
    // EP node  11075
    // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_3 = packet_consume(pkt, 12);
    // EP node  11076
    // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
    buffer_t guarded_map_table_1249835474944_key_0(4);
    guarded_map_table_1249835474944_key_0[0] = *(u8*)(hdr_3 + 1);
    guarded_map_table_1249835474944_key_0[1] = *(u8*)(hdr_3 + 2);
    guarded_map_table_1249835474944_key_0[2] = *(u8*)(hdr_3 + 3);
    guarded_map_table_1249835474944_key_0[3] = *(u8*)(hdr_3 + 4);
    u32 value_0;
    bool found_0 = state->guarded_map_table_1249835474944.get(guarded_map_table_1249835474944_key_0, value_0);
    // EP node  11077
    // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
    if ((0) == (found_0)) {
      // EP node  11078
      // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
      // EP node  11081
      // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
      if ((1) == (*(u8*)(hdr_3 + 0))) {
        // EP node  11082
        // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
        // EP node  13608
        // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
        u32 allocated_index_0;
        bool success_0 = state->dchain_table_1240708677632.allocate_new_index(allocated_index_0);
        // EP node  13675
        // BDD node 17:if ((Eq (w32 0) (ReadLSB w32 (w32 0) not_out_of_space__16))
        if ((0) == (success_0)) {
          // EP node  13676
          // BDD node 17:if ((Eq (w32 0) (ReadLSB w32 (w32 0) not_out_of_space__16))
          // EP node  14489
          // BDD node 18:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101625557760)[(Concat w96 (Read w8 (w32 1) DEVICE) (Concat w88 (Read w8 (w32 0) DEVICE) (ReadLSB w80 (w32 768) packet_chunks)))])
          const u8 hdr_3_14489_b10 = bswap32(cpu_hdr_extra->DEVICE) & 0xffull;
          const u8 hdr_3_14489_b11 = (bswap32(cpu_hdr_extra->DEVICE)>>8) & 0xffull;
          hdr_3[10] = hdr_3_14489_b10;
          hdr_3[11] = hdr_3_14489_b11;
          // EP node  14806
          // BDD node 22:FORWARD
          cpu_hdr->egress_dev = bswap16(0);
        } else {
          // EP node  13677
          // BDD node 17:if ((Eq (w32 0) (ReadLSB w32 (w32 0) not_out_of_space__16))
          // EP node  13815
          // BDD node 24:map_put(map:(w64 1249835474944), key:(w64 1239634935808)[(ReadLSB w32 (w32 769) packet_chunks) -> (ReadLSB w32 (w32 769) packet_chunks)], value:(ReadLSB w32 (w32 0) new_index__16))
          buffer_t guarded_map_table_1249835474944_key_1(4);
          guarded_map_table_1249835474944_key_1[0] = *(u8*)(hdr_3 + 1);
          guarded_map_table_1249835474944_key_1[1] = *(u8*)(hdr_3 + 2);
          guarded_map_table_1249835474944_key_1[2] = *(u8*)(hdr_3 + 3);
          guarded_map_table_1249835474944_key_1[3] = *(u8*)(hdr_3 + 4);
          state->guarded_map_table_1249835474944.put(guarded_map_table_1249835474944_key_1, allocated_index_0);
          // EP node  13886
          // BDD node 26:vector_borrow(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) new_index__16), val_out:(w64 1649846255616)[ -> (w64 1240167612416)])
          // EP node  14030
          // BDD node 27:vector_return(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) new_index__16), value:(w64 1240167612416)[(ReadLSB w32 (w32 773) packet_chunks)])
          buffer_t vector_register_1251982962688_value_0(4);
          vector_register_1251982962688_value_0[0] = *(u8*)(hdr_3 + 5);
          vector_register_1251982962688_value_0[1] = *(u8*)(hdr_3 + 6);
          vector_register_1251982962688_value_0[2] = *(u8*)(hdr_3 + 7);
          vector_register_1251982962688_value_0[3] = *(u8*)(hdr_3 + 8);
          state->vector_register_1251982962688.put(allocated_index_0, vector_register_1251982962688_value_0);
          // EP node  14104
          // BDD node 28:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101625557760)[(Concat w96 (Read w8 (w32 779) packet_chunks) (Concat w88 (Read w8 (w32 778) packet_chunks) (Concat w80 (w8 1) (ReadLSB w72 (w32 768) packet_chunks))))])
          const u8 hdr_3_14104_b9 = 1;
          hdr_3[9] = hdr_3_14104_b9;
          // EP node  14179
          // BDD node 29:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101625557504)[(Concat w64 (Read w8 (w32 519) packet_chunks) (Concat w56 (Read w8 (w32 518) packet_chunks) (Concat w48 (Read w8 (w32 517) packet_chunks) (Concat w40 (Read w8 (w32 516) packet_chunks) (Concat w32 (Read w8 (w32 513) packet_chunks) (Concat w24 (Read w8 (w32 512) packet_chunks) (ReadLSB w16 (w32 514) packet_chunks)))))))])
          std::swap(hdr_2[0], hdr_2[2]);
          std::swap(hdr_2[1], hdr_2[3]);
          // EP node  14255
          // BDD node 30:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101625557248)[(Concat w160 (Read w8 (w32 271) packet_chunks) (Concat w152 (Read w8 (w32 270) packet_chunks) (Concat w144 (Read w8 (w32 269) packet_chunks) (Concat w136 (Read w8 (w32 268) packet_chunks) (Concat w128 (Read w8 (w32 275) packet_chunks) (Concat w120 (Read w8 (w32 274) packet_chunks) (Concat w112 (Read w8 (w32 273) packet_chunks) (Concat w104 (Read w8 (w32 272) packet_chunks) (ReadLSB w96 (w32 256) packet_chunks)))))))))])
          std::swap(hdr_1[12], hdr_1[16]);
          std::swap(hdr_1[13], hdr_1[17]);
          std::swap(hdr_1[14], hdr_1[18]);
          std::swap(hdr_1[15], hdr_1[19]);
          // EP node  14332
          // BDD node 31:packet_return_chunk(p:(w64 1248761737328), the_chunk:(w64 1101625556992)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (Read w8 (w32 5) packet_chunks) (Concat w88 (Read w8 (w32 4) packet_chunks) (Concat w80 (Read w8 (w32 3) packet_chunks) (Concat w72 (Read w8 (w32 2) packet_chunks) (Concat w64 (Read w8 (w32 1) packet_chunks) (Concat w56 (Read w8 (w32 0) packet_chunks) (ReadLSB w48 (w32 6) packet_chunks)))))))))])
          std::swap(hdr_0[0], hdr_0[6]);
          std::swap(hdr_0[1], hdr_0[7]);
          std::swap(hdr_0[2], hdr_0[8]);
          std::swap(hdr_0[3], hdr_0[9]);
          std::swap(hdr_0[4], hdr_0[10]);
          std::swap(hdr_0[5], hdr_0[11]);
          // EP node  14410
          // BDD node 32:FORWARD
          cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
        }
      } else {
        // EP node  11083
        // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
        // EP node  11084
        // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
        result.abort_transaction = true;
        cpu_hdr->trigger_dataplane_execution = 1;
        return result;
      }
    } else {
      // EP node  11079
      // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
      // EP node  11080
      // BDD node 16:dchain_allocate_new_index(chain:(w64 1240708677632), index_out:(w64 1649779146752)[(w32 2880154539) -> (ReadLSB w32 (w32 0) new_index__16)], time:(ReadLSB w64 (w32 0) next_time))
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    }
  }


  if (trigger_update_ipv4_tcpudp_checksums) {
    update_ipv4_tcpudp_checksums(l3_hdr, l4_hdr);
  }

  return result;
}

int main(int argc, char **argv) { SYNAPSE_CONTROLLER_MAIN(argc, argv) }
