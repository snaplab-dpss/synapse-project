#include <sycon/sycon.h>
#include <sycon/libnf.h>

using namespace sycon;

struct state_t : public nf_state_t {
  IngressPortToNFDev ingress_port_to_nf_dev;
  ForwardingTbl forwarding_tbl;
  VectorRegister vector_register_1249835474944;
  libnf::Vector *cpu_vector_1247687987200 = nullptr;
  libnf::Vector *cpu_vector_1251982962688 = nullptr;
  VectorRegister vector_register_1248761733120;
  VectorRegister vector_register_1246614245376;
  libnf::Vector *cpu_vector_1253056708608 = nullptr;
  libnf::LPM *cpu_lpm_1240708677632 = nullptr;
  libnf::LPM *cpu_lpm_1240373133312 = nullptr;

  state_t()
    : ingress_port_to_nf_dev(),
      forwarding_tbl(),
      vector_register_1249835474944("vector_register_1249835474944",{"Ingress.vector_register_1249835474944_0","Ingress.vector_register_1249835474944_1",}),
      vector_register_1248761733120("vector_register_1248761733120",{"Ingress.vector_register_1248761733120_0",}),
      vector_register_1246614245376("vector_register_1246614245376",{"Ingress.vector_register_1246614245376_0",})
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
  // BDD node 0:vector_allocate(elem_size:(w32 8), capacity:(w32 65536), vector_out:(w64 1244265447424)[(w64 0) -> (w64 1249835474944)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 1:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447432)[(w64 0) -> (w64 1247687987200)])
  // Module VectorAllocate
  libnf::vector_allocate(4, 65536, &state->cpu_vector_1247687987200);
  // BDD node 2:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447440)[(w64 0) -> (w64 1251982962688)])
  // Module VectorAllocate
  libnf::vector_allocate(4, 65536, &state->cpu_vector_1251982962688);
  // BDD node 3:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447448)[(w64 0) -> (w64 1248761733120)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 4:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447456)[(w64 0) -> (w64 1246614245376)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 5:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447464)[(w64 0) -> (w64 1253056708608)])
  // Module VectorAllocate
  libnf::vector_allocate(4, 65536, &state->cpu_vector_1253056708608);
  // BDD node 6:lpm_allocate(capacity:(w32 28), key_size:(w32 9), lpm_out:(w64 1244265447472)[(w64 0) -> (w64 1240708677632)])
  // Module LPMAllocate
  libnf::lpm_allocate(28, 9, &state->cpu_lpm_1240708677632);
  // BDD node 7:lpm_allocate(capacity:(w32 28), key_size:(w32 9), lpm_out:(w64 1244265447480)[(w64 0) -> (w64 1240373133312)])
  // Module LPMAllocate
  libnf::lpm_allocate(28, 9, &state->cpu_lpm_1240373133312);
  // BDD node 8:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903104)[(w72 4294967302) -> (w72 4294967302)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_0(9);
  lpm_prefix_0[0] = 6;
  lpm_prefix_0[1] = 0;
  lpm_prefix_0[2] = 0;
  lpm_prefix_0[3] = 0;
  lpm_prefix_0[4] = 1;
  lpm_prefix_0[5] = 0;
  lpm_prefix_0[6] = 0;
  lpm_prefix_0[7] = 0;
  lpm_prefix_0[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_0.data, 57, 1);
  // BDD node 9:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903104)[(w72 4294967302) -> (w72 4294967302)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_1(9);
  lpm_prefix_1[0] = 6;
  lpm_prefix_1[1] = 0;
  lpm_prefix_1[2] = 0;
  lpm_prefix_1[3] = 0;
  lpm_prefix_1[4] = 1;
  lpm_prefix_1[5] = 0;
  lpm_prefix_1[6] = 0;
  lpm_prefix_1[7] = 0;
  lpm_prefix_1[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_1.data, 57, 1);
  // BDD node 10:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903113)[(w72 8589934598) -> (w72 8589934598)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_2(9);
  lpm_prefix_2[0] = 6;
  lpm_prefix_2[1] = 0;
  lpm_prefix_2[2] = 0;
  lpm_prefix_2[3] = 0;
  lpm_prefix_2[4] = 2;
  lpm_prefix_2[5] = 0;
  lpm_prefix_2[6] = 0;
  lpm_prefix_2[7] = 0;
  lpm_prefix_2[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_2.data, 57, 1);
  // BDD node 11:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903113)[(w72 8589934598) -> (w72 8589934598)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_3(9);
  lpm_prefix_3[0] = 6;
  lpm_prefix_3[1] = 0;
  lpm_prefix_3[2] = 0;
  lpm_prefix_3[3] = 0;
  lpm_prefix_3[4] = 2;
  lpm_prefix_3[5] = 0;
  lpm_prefix_3[6] = 0;
  lpm_prefix_3[7] = 0;
  lpm_prefix_3[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_3.data, 57, 1);
  // BDD node 12:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903122)[(w72 12884901894) -> (w72 12884901894)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_4(9);
  lpm_prefix_4[0] = 6;
  lpm_prefix_4[1] = 0;
  lpm_prefix_4[2] = 0;
  lpm_prefix_4[3] = 0;
  lpm_prefix_4[4] = 3;
  lpm_prefix_4[5] = 0;
  lpm_prefix_4[6] = 0;
  lpm_prefix_4[7] = 0;
  lpm_prefix_4[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_4.data, 57, 1);
  // BDD node 13:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903122)[(w72 12884901894) -> (w72 12884901894)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_5(9);
  lpm_prefix_5[0] = 6;
  lpm_prefix_5[1] = 0;
  lpm_prefix_5[2] = 0;
  lpm_prefix_5[3] = 0;
  lpm_prefix_5[4] = 3;
  lpm_prefix_5[5] = 0;
  lpm_prefix_5[6] = 0;
  lpm_prefix_5[7] = 0;
  lpm_prefix_5[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_5.data, 57, 1);
  // BDD node 14:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903131)[(w72 17179869190) -> (w72 17179869190)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_6(9);
  lpm_prefix_6[0] = 6;
  lpm_prefix_6[1] = 0;
  lpm_prefix_6[2] = 0;
  lpm_prefix_6[3] = 0;
  lpm_prefix_6[4] = 4;
  lpm_prefix_6[5] = 0;
  lpm_prefix_6[6] = 0;
  lpm_prefix_6[7] = 0;
  lpm_prefix_6[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_6.data, 57, 1);
  // BDD node 15:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903131)[(w72 17179869190) -> (w72 17179869190)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_7(9);
  lpm_prefix_7[0] = 6;
  lpm_prefix_7[1] = 0;
  lpm_prefix_7[2] = 0;
  lpm_prefix_7[3] = 0;
  lpm_prefix_7[4] = 4;
  lpm_prefix_7[5] = 0;
  lpm_prefix_7[6] = 0;
  lpm_prefix_7[7] = 0;
  lpm_prefix_7[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_7.data, 57, 1);
  // BDD node 16:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903140)[(w72 21474836486) -> (w72 21474836486)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_8(9);
  lpm_prefix_8[0] = 6;
  lpm_prefix_8[1] = 0;
  lpm_prefix_8[2] = 0;
  lpm_prefix_8[3] = 0;
  lpm_prefix_8[4] = 5;
  lpm_prefix_8[5] = 0;
  lpm_prefix_8[6] = 0;
  lpm_prefix_8[7] = 0;
  lpm_prefix_8[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_8.data, 57, 1);
  // BDD node 17:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903140)[(w72 21474836486) -> (w72 21474836486)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_9(9);
  lpm_prefix_9[0] = 6;
  lpm_prefix_9[1] = 0;
  lpm_prefix_9[2] = 0;
  lpm_prefix_9[3] = 0;
  lpm_prefix_9[4] = 5;
  lpm_prefix_9[5] = 0;
  lpm_prefix_9[6] = 0;
  lpm_prefix_9[7] = 0;
  lpm_prefix_9[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_9.data, 57, 1);
  // BDD node 18:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903149)[(w72 25769803782) -> (w72 25769803782)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_10(9);
  lpm_prefix_10[0] = 6;
  lpm_prefix_10[1] = 0;
  lpm_prefix_10[2] = 0;
  lpm_prefix_10[3] = 0;
  lpm_prefix_10[4] = 6;
  lpm_prefix_10[5] = 0;
  lpm_prefix_10[6] = 0;
  lpm_prefix_10[7] = 0;
  lpm_prefix_10[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_10.data, 57, 1);
  // BDD node 19:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903149)[(w72 25769803782) -> (w72 25769803782)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_11(9);
  lpm_prefix_11[0] = 6;
  lpm_prefix_11[1] = 0;
  lpm_prefix_11[2] = 0;
  lpm_prefix_11[3] = 0;
  lpm_prefix_11[4] = 6;
  lpm_prefix_11[5] = 0;
  lpm_prefix_11[6] = 0;
  lpm_prefix_11[7] = 0;
  lpm_prefix_11[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_11.data, 57, 1);
  // BDD node 20:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903158)[(w72 30064771078) -> (w72 30064771078)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_12(9);
  lpm_prefix_12[0] = 6;
  lpm_prefix_12[1] = 0;
  lpm_prefix_12[2] = 0;
  lpm_prefix_12[3] = 0;
  lpm_prefix_12[4] = 7;
  lpm_prefix_12[5] = 0;
  lpm_prefix_12[6] = 0;
  lpm_prefix_12[7] = 0;
  lpm_prefix_12[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_12.data, 57, 1);
  // BDD node 21:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903158)[(w72 30064771078) -> (w72 30064771078)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_13(9);
  lpm_prefix_13[0] = 6;
  lpm_prefix_13[1] = 0;
  lpm_prefix_13[2] = 0;
  lpm_prefix_13[3] = 0;
  lpm_prefix_13[4] = 7;
  lpm_prefix_13[5] = 0;
  lpm_prefix_13[6] = 0;
  lpm_prefix_13[7] = 0;
  lpm_prefix_13[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_13.data, 57, 1);
  // BDD node 22:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903167)[(w72 34359738374) -> (w72 34359738374)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_14(9);
  lpm_prefix_14[0] = 6;
  lpm_prefix_14[1] = 0;
  lpm_prefix_14[2] = 0;
  lpm_prefix_14[3] = 0;
  lpm_prefix_14[4] = 8;
  lpm_prefix_14[5] = 0;
  lpm_prefix_14[6] = 0;
  lpm_prefix_14[7] = 0;
  lpm_prefix_14[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_14.data, 57, 1);
  // BDD node 23:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903167)[(w72 34359738374) -> (w72 34359738374)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_15(9);
  lpm_prefix_15[0] = 6;
  lpm_prefix_15[1] = 0;
  lpm_prefix_15[2] = 0;
  lpm_prefix_15[3] = 0;
  lpm_prefix_15[4] = 8;
  lpm_prefix_15[5] = 0;
  lpm_prefix_15[6] = 0;
  lpm_prefix_15[7] = 0;
  lpm_prefix_15[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_15.data, 57, 1);
  // BDD node 24:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903176)[(w72 38654705670) -> (w72 38654705670)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_16(9);
  lpm_prefix_16[0] = 6;
  lpm_prefix_16[1] = 0;
  lpm_prefix_16[2] = 0;
  lpm_prefix_16[3] = 0;
  lpm_prefix_16[4] = 9;
  lpm_prefix_16[5] = 0;
  lpm_prefix_16[6] = 0;
  lpm_prefix_16[7] = 0;
  lpm_prefix_16[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_16.data, 57, 1);
  // BDD node 25:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903176)[(w72 38654705670) -> (w72 38654705670)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_17(9);
  lpm_prefix_17[0] = 6;
  lpm_prefix_17[1] = 0;
  lpm_prefix_17[2] = 0;
  lpm_prefix_17[3] = 0;
  lpm_prefix_17[4] = 9;
  lpm_prefix_17[5] = 0;
  lpm_prefix_17[6] = 0;
  lpm_prefix_17[7] = 0;
  lpm_prefix_17[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_17.data, 57, 1);
  // BDD node 26:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903185)[(w72 42949672966) -> (w72 42949672966)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_18(9);
  lpm_prefix_18[0] = 6;
  lpm_prefix_18[1] = 0;
  lpm_prefix_18[2] = 0;
  lpm_prefix_18[3] = 0;
  lpm_prefix_18[4] = 10;
  lpm_prefix_18[5] = 0;
  lpm_prefix_18[6] = 0;
  lpm_prefix_18[7] = 0;
  lpm_prefix_18[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_18.data, 57, 1);
  // BDD node 27:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903185)[(w72 42949672966) -> (w72 42949672966)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_19(9);
  lpm_prefix_19[0] = 6;
  lpm_prefix_19[1] = 0;
  lpm_prefix_19[2] = 0;
  lpm_prefix_19[3] = 0;
  lpm_prefix_19[4] = 10;
  lpm_prefix_19[5] = 0;
  lpm_prefix_19[6] = 0;
  lpm_prefix_19[7] = 0;
  lpm_prefix_19[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_19.data, 57, 1);
  // BDD node 28:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903194)[(w72 47244640262) -> (w72 47244640262)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_20(9);
  lpm_prefix_20[0] = 6;
  lpm_prefix_20[1] = 0;
  lpm_prefix_20[2] = 0;
  lpm_prefix_20[3] = 0;
  lpm_prefix_20[4] = 11;
  lpm_prefix_20[5] = 0;
  lpm_prefix_20[6] = 0;
  lpm_prefix_20[7] = 0;
  lpm_prefix_20[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_20.data, 57, 1);
  // BDD node 29:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903194)[(w72 47244640262) -> (w72 47244640262)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_21(9);
  lpm_prefix_21[0] = 6;
  lpm_prefix_21[1] = 0;
  lpm_prefix_21[2] = 0;
  lpm_prefix_21[3] = 0;
  lpm_prefix_21[4] = 11;
  lpm_prefix_21[5] = 0;
  lpm_prefix_21[6] = 0;
  lpm_prefix_21[7] = 0;
  lpm_prefix_21[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_21.data, 57, 1);
  // BDD node 30:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903203)[(w72 51539607558) -> (w72 51539607558)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_22(9);
  lpm_prefix_22[0] = 6;
  lpm_prefix_22[1] = 0;
  lpm_prefix_22[2] = 0;
  lpm_prefix_22[3] = 0;
  lpm_prefix_22[4] = 12;
  lpm_prefix_22[5] = 0;
  lpm_prefix_22[6] = 0;
  lpm_prefix_22[7] = 0;
  lpm_prefix_22[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_22.data, 57, 1);
  // BDD node 31:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903203)[(w72 51539607558) -> (w72 51539607558)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_23(9);
  lpm_prefix_23[0] = 6;
  lpm_prefix_23[1] = 0;
  lpm_prefix_23[2] = 0;
  lpm_prefix_23[3] = 0;
  lpm_prefix_23[4] = 12;
  lpm_prefix_23[5] = 0;
  lpm_prefix_23[6] = 0;
  lpm_prefix_23[7] = 0;
  lpm_prefix_23[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_23.data, 57, 1);
  // BDD node 32:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903212)[(w72 55834574854) -> (w72 55834574854)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_24(9);
  lpm_prefix_24[0] = 6;
  lpm_prefix_24[1] = 0;
  lpm_prefix_24[2] = 0;
  lpm_prefix_24[3] = 0;
  lpm_prefix_24[4] = 13;
  lpm_prefix_24[5] = 0;
  lpm_prefix_24[6] = 0;
  lpm_prefix_24[7] = 0;
  lpm_prefix_24[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_24.data, 57, 1);
  // BDD node 33:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903212)[(w72 55834574854) -> (w72 55834574854)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_25(9);
  lpm_prefix_25[0] = 6;
  lpm_prefix_25[1] = 0;
  lpm_prefix_25[2] = 0;
  lpm_prefix_25[3] = 0;
  lpm_prefix_25[4] = 13;
  lpm_prefix_25[5] = 0;
  lpm_prefix_25[6] = 0;
  lpm_prefix_25[7] = 0;
  lpm_prefix_25[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_25.data, 57, 1);
  // BDD node 34:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903221)[(w72 60129542150) -> (w72 60129542150)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_26(9);
  lpm_prefix_26[0] = 6;
  lpm_prefix_26[1] = 0;
  lpm_prefix_26[2] = 0;
  lpm_prefix_26[3] = 0;
  lpm_prefix_26[4] = 14;
  lpm_prefix_26[5] = 0;
  lpm_prefix_26[6] = 0;
  lpm_prefix_26[7] = 0;
  lpm_prefix_26[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_26.data, 57, 1);
  // BDD node 35:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903221)[(w72 60129542150) -> (w72 60129542150)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_27(9);
  lpm_prefix_27[0] = 6;
  lpm_prefix_27[1] = 0;
  lpm_prefix_27[2] = 0;
  lpm_prefix_27[3] = 0;
  lpm_prefix_27[4] = 14;
  lpm_prefix_27[5] = 0;
  lpm_prefix_27[6] = 0;
  lpm_prefix_27[7] = 0;
  lpm_prefix_27[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_27.data, 57, 1);
  // BDD node 36:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903230)[(w72 4294967313) -> (w72 4294967313)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_28(9);
  lpm_prefix_28[0] = 17;
  lpm_prefix_28[1] = 0;
  lpm_prefix_28[2] = 0;
  lpm_prefix_28[3] = 0;
  lpm_prefix_28[4] = 1;
  lpm_prefix_28[5] = 0;
  lpm_prefix_28[6] = 0;
  lpm_prefix_28[7] = 0;
  lpm_prefix_28[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_28.data, 57, 1);
  // BDD node 37:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903230)[(w72 4294967313) -> (w72 4294967313)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_29(9);
  lpm_prefix_29[0] = 17;
  lpm_prefix_29[1] = 0;
  lpm_prefix_29[2] = 0;
  lpm_prefix_29[3] = 0;
  lpm_prefix_29[4] = 1;
  lpm_prefix_29[5] = 0;
  lpm_prefix_29[6] = 0;
  lpm_prefix_29[7] = 0;
  lpm_prefix_29[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_29.data, 57, 1);
  // BDD node 38:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903239)[(w72 8589934609) -> (w72 8589934609)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_30(9);
  lpm_prefix_30[0] = 17;
  lpm_prefix_30[1] = 0;
  lpm_prefix_30[2] = 0;
  lpm_prefix_30[3] = 0;
  lpm_prefix_30[4] = 2;
  lpm_prefix_30[5] = 0;
  lpm_prefix_30[6] = 0;
  lpm_prefix_30[7] = 0;
  lpm_prefix_30[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_30.data, 57, 1);
  // BDD node 39:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903239)[(w72 8589934609) -> (w72 8589934609)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_31(9);
  lpm_prefix_31[0] = 17;
  lpm_prefix_31[1] = 0;
  lpm_prefix_31[2] = 0;
  lpm_prefix_31[3] = 0;
  lpm_prefix_31[4] = 2;
  lpm_prefix_31[5] = 0;
  lpm_prefix_31[6] = 0;
  lpm_prefix_31[7] = 0;
  lpm_prefix_31[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_31.data, 57, 1);
  // BDD node 40:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903248)[(w72 12884901905) -> (w72 12884901905)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_32(9);
  lpm_prefix_32[0] = 17;
  lpm_prefix_32[1] = 0;
  lpm_prefix_32[2] = 0;
  lpm_prefix_32[3] = 0;
  lpm_prefix_32[4] = 3;
  lpm_prefix_32[5] = 0;
  lpm_prefix_32[6] = 0;
  lpm_prefix_32[7] = 0;
  lpm_prefix_32[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_32.data, 57, 1);
  // BDD node 41:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903248)[(w72 12884901905) -> (w72 12884901905)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_33(9);
  lpm_prefix_33[0] = 17;
  lpm_prefix_33[1] = 0;
  lpm_prefix_33[2] = 0;
  lpm_prefix_33[3] = 0;
  lpm_prefix_33[4] = 3;
  lpm_prefix_33[5] = 0;
  lpm_prefix_33[6] = 0;
  lpm_prefix_33[7] = 0;
  lpm_prefix_33[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_33.data, 57, 1);
  // BDD node 42:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903257)[(w72 17179869201) -> (w72 17179869201)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_34(9);
  lpm_prefix_34[0] = 17;
  lpm_prefix_34[1] = 0;
  lpm_prefix_34[2] = 0;
  lpm_prefix_34[3] = 0;
  lpm_prefix_34[4] = 4;
  lpm_prefix_34[5] = 0;
  lpm_prefix_34[6] = 0;
  lpm_prefix_34[7] = 0;
  lpm_prefix_34[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_34.data, 57, 1);
  // BDD node 43:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903257)[(w72 17179869201) -> (w72 17179869201)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_35(9);
  lpm_prefix_35[0] = 17;
  lpm_prefix_35[1] = 0;
  lpm_prefix_35[2] = 0;
  lpm_prefix_35[3] = 0;
  lpm_prefix_35[4] = 4;
  lpm_prefix_35[5] = 0;
  lpm_prefix_35[6] = 0;
  lpm_prefix_35[7] = 0;
  lpm_prefix_35[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_35.data, 57, 1);
  // BDD node 44:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903266)[(w72 21474836497) -> (w72 21474836497)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_36(9);
  lpm_prefix_36[0] = 17;
  lpm_prefix_36[1] = 0;
  lpm_prefix_36[2] = 0;
  lpm_prefix_36[3] = 0;
  lpm_prefix_36[4] = 5;
  lpm_prefix_36[5] = 0;
  lpm_prefix_36[6] = 0;
  lpm_prefix_36[7] = 0;
  lpm_prefix_36[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_36.data, 57, 1);
  // BDD node 45:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903266)[(w72 21474836497) -> (w72 21474836497)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_37(9);
  lpm_prefix_37[0] = 17;
  lpm_prefix_37[1] = 0;
  lpm_prefix_37[2] = 0;
  lpm_prefix_37[3] = 0;
  lpm_prefix_37[4] = 5;
  lpm_prefix_37[5] = 0;
  lpm_prefix_37[6] = 0;
  lpm_prefix_37[7] = 0;
  lpm_prefix_37[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_37.data, 57, 1);
  // BDD node 46:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903275)[(w72 25769803793) -> (w72 25769803793)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_38(9);
  lpm_prefix_38[0] = 17;
  lpm_prefix_38[1] = 0;
  lpm_prefix_38[2] = 0;
  lpm_prefix_38[3] = 0;
  lpm_prefix_38[4] = 6;
  lpm_prefix_38[5] = 0;
  lpm_prefix_38[6] = 0;
  lpm_prefix_38[7] = 0;
  lpm_prefix_38[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_38.data, 57, 1);
  // BDD node 47:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903275)[(w72 25769803793) -> (w72 25769803793)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_39(9);
  lpm_prefix_39[0] = 17;
  lpm_prefix_39[1] = 0;
  lpm_prefix_39[2] = 0;
  lpm_prefix_39[3] = 0;
  lpm_prefix_39[4] = 6;
  lpm_prefix_39[5] = 0;
  lpm_prefix_39[6] = 0;
  lpm_prefix_39[7] = 0;
  lpm_prefix_39[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_39.data, 57, 1);
  // BDD node 48:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903284)[(w72 30064771089) -> (w72 30064771089)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_40(9);
  lpm_prefix_40[0] = 17;
  lpm_prefix_40[1] = 0;
  lpm_prefix_40[2] = 0;
  lpm_prefix_40[3] = 0;
  lpm_prefix_40[4] = 7;
  lpm_prefix_40[5] = 0;
  lpm_prefix_40[6] = 0;
  lpm_prefix_40[7] = 0;
  lpm_prefix_40[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_40.data, 57, 1);
  // BDD node 49:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903284)[(w72 30064771089) -> (w72 30064771089)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_41(9);
  lpm_prefix_41[0] = 17;
  lpm_prefix_41[1] = 0;
  lpm_prefix_41[2] = 0;
  lpm_prefix_41[3] = 0;
  lpm_prefix_41[4] = 7;
  lpm_prefix_41[5] = 0;
  lpm_prefix_41[6] = 0;
  lpm_prefix_41[7] = 0;
  lpm_prefix_41[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_41.data, 57, 1);
  // BDD node 50:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903293)[(w72 34359738385) -> (w72 34359738385)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_42(9);
  lpm_prefix_42[0] = 17;
  lpm_prefix_42[1] = 0;
  lpm_prefix_42[2] = 0;
  lpm_prefix_42[3] = 0;
  lpm_prefix_42[4] = 8;
  lpm_prefix_42[5] = 0;
  lpm_prefix_42[6] = 0;
  lpm_prefix_42[7] = 0;
  lpm_prefix_42[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_42.data, 57, 1);
  // BDD node 51:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903293)[(w72 34359738385) -> (w72 34359738385)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_43(9);
  lpm_prefix_43[0] = 17;
  lpm_prefix_43[1] = 0;
  lpm_prefix_43[2] = 0;
  lpm_prefix_43[3] = 0;
  lpm_prefix_43[4] = 8;
  lpm_prefix_43[5] = 0;
  lpm_prefix_43[6] = 0;
  lpm_prefix_43[7] = 0;
  lpm_prefix_43[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_43.data, 57, 1);
  // BDD node 52:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903302)[(w72 38654705681) -> (w72 38654705681)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_44(9);
  lpm_prefix_44[0] = 17;
  lpm_prefix_44[1] = 0;
  lpm_prefix_44[2] = 0;
  lpm_prefix_44[3] = 0;
  lpm_prefix_44[4] = 9;
  lpm_prefix_44[5] = 0;
  lpm_prefix_44[6] = 0;
  lpm_prefix_44[7] = 0;
  lpm_prefix_44[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_44.data, 57, 1);
  // BDD node 53:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903302)[(w72 38654705681) -> (w72 38654705681)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_45(9);
  lpm_prefix_45[0] = 17;
  lpm_prefix_45[1] = 0;
  lpm_prefix_45[2] = 0;
  lpm_prefix_45[3] = 0;
  lpm_prefix_45[4] = 9;
  lpm_prefix_45[5] = 0;
  lpm_prefix_45[6] = 0;
  lpm_prefix_45[7] = 0;
  lpm_prefix_45[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_45.data, 57, 1);
  // BDD node 54:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903311)[(w72 42949672977) -> (w72 42949672977)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_46(9);
  lpm_prefix_46[0] = 17;
  lpm_prefix_46[1] = 0;
  lpm_prefix_46[2] = 0;
  lpm_prefix_46[3] = 0;
  lpm_prefix_46[4] = 10;
  lpm_prefix_46[5] = 0;
  lpm_prefix_46[6] = 0;
  lpm_prefix_46[7] = 0;
  lpm_prefix_46[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_46.data, 57, 1);
  // BDD node 55:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903311)[(w72 42949672977) -> (w72 42949672977)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_47(9);
  lpm_prefix_47[0] = 17;
  lpm_prefix_47[1] = 0;
  lpm_prefix_47[2] = 0;
  lpm_prefix_47[3] = 0;
  lpm_prefix_47[4] = 10;
  lpm_prefix_47[5] = 0;
  lpm_prefix_47[6] = 0;
  lpm_prefix_47[7] = 0;
  lpm_prefix_47[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_47.data, 57, 1);
  // BDD node 56:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903320)[(w72 47244640273) -> (w72 47244640273)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_48(9);
  lpm_prefix_48[0] = 17;
  lpm_prefix_48[1] = 0;
  lpm_prefix_48[2] = 0;
  lpm_prefix_48[3] = 0;
  lpm_prefix_48[4] = 11;
  lpm_prefix_48[5] = 0;
  lpm_prefix_48[6] = 0;
  lpm_prefix_48[7] = 0;
  lpm_prefix_48[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_48.data, 57, 1);
  // BDD node 57:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903320)[(w72 47244640273) -> (w72 47244640273)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_49(9);
  lpm_prefix_49[0] = 17;
  lpm_prefix_49[1] = 0;
  lpm_prefix_49[2] = 0;
  lpm_prefix_49[3] = 0;
  lpm_prefix_49[4] = 11;
  lpm_prefix_49[5] = 0;
  lpm_prefix_49[6] = 0;
  lpm_prefix_49[7] = 0;
  lpm_prefix_49[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_49.data, 57, 1);
  // BDD node 58:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903329)[(w72 51539607569) -> (w72 51539607569)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_50(9);
  lpm_prefix_50[0] = 17;
  lpm_prefix_50[1] = 0;
  lpm_prefix_50[2] = 0;
  lpm_prefix_50[3] = 0;
  lpm_prefix_50[4] = 12;
  lpm_prefix_50[5] = 0;
  lpm_prefix_50[6] = 0;
  lpm_prefix_50[7] = 0;
  lpm_prefix_50[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_50.data, 57, 1);
  // BDD node 59:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903329)[(w72 51539607569) -> (w72 51539607569)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_51(9);
  lpm_prefix_51[0] = 17;
  lpm_prefix_51[1] = 0;
  lpm_prefix_51[2] = 0;
  lpm_prefix_51[3] = 0;
  lpm_prefix_51[4] = 12;
  lpm_prefix_51[5] = 0;
  lpm_prefix_51[6] = 0;
  lpm_prefix_51[7] = 0;
  lpm_prefix_51[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_51.data, 57, 1);
  // BDD node 60:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903338)[(w72 55834574865) -> (w72 55834574865)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_52(9);
  lpm_prefix_52[0] = 17;
  lpm_prefix_52[1] = 0;
  lpm_prefix_52[2] = 0;
  lpm_prefix_52[3] = 0;
  lpm_prefix_52[4] = 13;
  lpm_prefix_52[5] = 0;
  lpm_prefix_52[6] = 0;
  lpm_prefix_52[7] = 0;
  lpm_prefix_52[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_52.data, 57, 1);
  // BDD node 61:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903338)[(w72 55834574865) -> (w72 55834574865)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_53(9);
  lpm_prefix_53[0] = 17;
  lpm_prefix_53[1] = 0;
  lpm_prefix_53[2] = 0;
  lpm_prefix_53[3] = 0;
  lpm_prefix_53[4] = 13;
  lpm_prefix_53[5] = 0;
  lpm_prefix_53[6] = 0;
  lpm_prefix_53[7] = 0;
  lpm_prefix_53[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_53.data, 57, 1);
  // BDD node 62:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903347)[(w72 60129542161) -> (w72 60129542161)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_54(9);
  lpm_prefix_54[0] = 17;
  lpm_prefix_54[1] = 0;
  lpm_prefix_54[2] = 0;
  lpm_prefix_54[3] = 0;
  lpm_prefix_54[4] = 14;
  lpm_prefix_54[5] = 0;
  lpm_prefix_54[6] = 0;
  lpm_prefix_54[7] = 0;
  lpm_prefix_54[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240708677632, lpm_prefix_54.data, 57, 1);
  // BDD node 63:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903347)[(w72 60129542161) -> (w72 60129542161)], prefixlen:(w32 57), value:(w32 1))
  // Module LPMUpdate
  buffer_t lpm_prefix_55(9);
  lpm_prefix_55[0] = 17;
  lpm_prefix_55[1] = 0;
  lpm_prefix_55[2] = 0;
  lpm_prefix_55[3] = 0;
  lpm_prefix_55[4] = 14;
  lpm_prefix_55[5] = 0;
  lpm_prefix_55[6] = 0;
  lpm_prefix_55[7] = 0;
  lpm_prefix_55[8] = 0;
  libnf::lpm_update(state->cpu_lpm_1240373133312, lpm_prefix_55.data, 57, 1);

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
  u64 vector_data__70;
  u32 hash__69;
  u32 vector_data__73;
  u32 vector_data__75;
  u32 unrolled__0;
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
    // EP node  1522
    // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
    u8* hdr_0 = packet_consume(pkt, 14);
    // EP node  1523
    // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
    u8* hdr_1 = packet_consume(pkt, 20);
    // EP node  1524
    // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
    u8* hdr_2 = packet_consume(pkt, 4);
    // EP node  1525
    // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
    if (((bswap64(cpu_hdr_extra->vector_data__70) & 0xffffffffull) != (bswap32(cpu_hdr_extra->hash__69))) & ((((now>>16) & 0xffffffffull) - ((bswap64(cpu_hdr_extra->vector_data__70)>>32) & 0xffffffffull)) < (15258))) {
      // EP node  1526
      // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
      // EP node  1529
      // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
      buffer_t vector_register_1246614245376_cell_0;
      state->vector_register_1246614245376.get((bswap32(cpu_hdr_extra->unrolled__0)) & (65535), vector_register_1246614245376_cell_0);
      u32 value_0 = vector_register_1246614245376_cell_0.get(0, 4);
      // EP node  1530
      // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
      if (((((now>>16) & 0xffffffffull) - (bswap32(cpu_hdr_extra->vector_data__73))) < (15258)) & ((14) != (value_0))) {
        // EP node  1531
        // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
        // EP node  2598
        // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
        buffer_t vector_register_1246614245376_value_0(4);
        vector_register_1246614245376_value_0.set(0, 4, (1) + (value_0));
        state->vector_register_1246614245376.put((bswap32(cpu_hdr_extra->unrolled__0)) & (65535), vector_register_1246614245376_value_0);
        // EP node  2599
        // BDD node 78:vector_borrow(vector:(w64 1253056708608), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), val_out:(w64 1649980473344)[ -> (w64 1240028151808)])
        // EP node  2721
        // BDD node 79:vector_return(vector:(w64 1253056708608), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240028151808)[(Add w32 (ReadLSB w32 (w32 0) vector_data__78) (ZExt w32 (ReadMSB w16 (w32 258) packet_chunks)))])
        u8 *vector_cell_0;
        libnf::vector_borrow(state->cpu_vector_1253056708608, (bswap32(cpu_hdr_extra->unrolled__0)) & (65535), (void **)&vector_cell_0);
        u32 vector_value_0 = *(u32 *)vector_cell_0;
        vector_cell_0[0] = (u8)(((vector_value_0) + ((u16)(bswap16(*(u16*)(hdr_1 + 2))))));
        vector_cell_0[1] = (u8)(((vector_value_0) + ((u16)(bswap16(*(u16*)(hdr_1 + 2)))))>>8);
        vector_cell_0[2] = (u8)(((vector_value_0) + ((u16)(bswap16(*(u16*)(hdr_1 + 2)))))>>16);
        vector_cell_0[3] = (u8)(((vector_value_0) + ((u16)(bswap16(*(u16*)(hdr_1 + 2)))))>>24);
        libnf::vector_return(state->cpu_vector_1253056708608, (bswap32(cpu_hdr_extra->unrolled__0)) & (65535), vector_cell_0);
        // EP node  2970
        // BDD node 83:FORWARD
        cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
      } else {
        // EP node  1532
        // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
        // EP node  1533
        // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
        result.abort_transaction = true;
        cpu_hdr->trigger_dataplane_execution = 1;
        return result;
      }
    } else {
      // EP node  1527
      // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
      // EP node  1528
      // BDD node 77:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__75))])
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    }
  }
  else if (bswap16(cpu_hdr->code_path) == 1) {
    // EP node  1606
    // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
    u8* hdr_3 = packet_consume(pkt, 14);
    // EP node  1607
    // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
    u8* hdr_4 = packet_consume(pkt, 20);
    // EP node  1608
    // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
    u8* hdr_5 = packet_consume(pkt, 4);
    // EP node  1609
    // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
    if (((bswap64(cpu_hdr_extra->vector_data__70) & 0xffffffffull) != (bswap32(cpu_hdr_extra->hash__69))) & ((((now>>16) & 0xffffffffull) - ((bswap64(cpu_hdr_extra->vector_data__70)>>32) & 0xffffffffull)) < (15258))) {
      // EP node  1610
      // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
      // EP node  1613
      // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
      buffer_t vector_register_1246614245376_cell_1;
      state->vector_register_1246614245376.get((bswap32(cpu_hdr_extra->unrolled__0)) & (65535), vector_register_1246614245376_cell_1);
      u32 value_1 = vector_register_1246614245376_cell_1.get(0, 4);
      // EP node  1614
      // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
      if (((((now>>16) & 0xffffffffull) - (bswap32(cpu_hdr_extra->vector_data__73))) < (15258)) & ((14) != (value_1))) {
        // EP node  1615
        // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
        // EP node  1617
        // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
        result.abort_transaction = true;
        cpu_hdr->trigger_dataplane_execution = 1;
        return result;
      } else {
        // EP node  1616
        // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
        // EP node  3097
        // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
        buffer_t vector_register_1246614245376_value_1(4);
        vector_register_1246614245376_value_1.set(0, 4, 1);
        state->vector_register_1246614245376.put((bswap32(cpu_hdr_extra->unrolled__0)) & (65535), vector_register_1246614245376_value_1);
        // EP node  3098
        // BDD node 85:vector_borrow(vector:(w64 1253056708608), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), val_out:(w64 1649980473344)[ -> (w64 1240028151808)])
        u8 *vector_cell_1;
        libnf::vector_borrow(state->cpu_vector_1253056708608, (bswap32(cpu_hdr_extra->unrolled__0)) & (65535), (void **)&vector_cell_1);
        u32 vector_value_1 = *(u32 *)vector_cell_1;
        // EP node  3293
        // BDD node 86:vector_return(vector:(w64 1253056708608), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240028151808)[(ZExt w32 (ReadMSB w16 (w32 258) packet_chunks))])
        vector_cell_1[0] = *(u8*)(hdr_4 + 3);
        vector_cell_1[1] = *(u8*)(hdr_4 + 2);
        vector_cell_1[2] = (u8)(((u16)(bswap16(*(u16*)(hdr_4 + 2))))>>16);
        vector_cell_1[3] = (u8)(((u16)(bswap16(*(u16*)(hdr_4 + 2))))>>24);
        libnf::vector_return(state->cpu_vector_1253056708608, (bswap32(cpu_hdr_extra->unrolled__0)) & (65535), vector_cell_1);
        // EP node  3360
        // BDD node 87:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) vector_data__75)))
        if ((0) != (value_1)) {
          // EP node  3361
          // BDD node 87:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) vector_data__75)))
          // EP node  3429
          // BDD node 88:lpm_lookup(lpm:(w64 1240373133312), prefix:(w64 1650123079680)[(Concat w72 (Read w8 (w32 0) vector_data__85) (Concat w64 (Read w8 (w32 1) vector_data__85) (Concat w56 (Read w8 (w32 2) vector_data__85) (Concat w48 (Read w8 (w32 3) vector_data__85) (Concat w40 (Read w8 (w32 0) vector_data__75) (Concat w32 (Read w8 (w32 1) vector_data__75) (Concat w24 (Read w8 (w32 2) vector_data__75) (Concat w16 (Read w8 (w32 3) vector_data__75) (Read w8 (w32 265) packet_chunks))))))))) -> (Concat w72 (Read w8 (w32 0) vector_data__85) (Concat w64 (Read w8 (w32 1) vector_data__85) (Concat w56 (Read w8 (w32 2) vector_data__85) (Concat w48 (Read w8 (w32 3) vector_data__85) (Concat w40 (Read w8 (w32 0) vector_data__75) (Concat w32 (Read w8 (w32 1) vector_data__75) (Concat w24 (Read w8 (w32 2) vector_data__75) (Concat w16 (Read w8 (w32 3) vector_data__75) (Read w8 (w32 265) packet_chunks)))))))))], value_out:(w64 1649791729664)[(w32 2880154539) -> (ReadLSB w32 (w32 0) lpm_lookup_result__88)])
          buffer_t lpm_key_0(9);
          lpm_key_0[0] = *(u8*)(hdr_4 + 9);
          lpm_key_0[1] = (value_1>>24) & 0xffull;
          lpm_key_0[2] = (value_1>>16) & 0xffull;
          lpm_key_0[3] = (value_1>>8) & 0xffull;
          lpm_key_0[4] = value_1 & 0xffull;
          lpm_key_0[5] = (vector_value_1>>24) & 0xffull;
          lpm_key_0[6] = (vector_value_1>>16) & 0xffull;
          lpm_key_0[7] = (vector_value_1>>8) & 0xffull;
          lpm_key_0[8] = vector_value_1 & 0xffull;
          int lpm_value_0 = 0;
          int lpm_match_0 = libnf::lpm_lookup(state->cpu_lpm_1240373133312, lpm_key_0.data, &lpm_value_0);
          // EP node  3639
          // BDD node 91:if ((Eq (w32 0) (ReadLSB w32 (w32 0) lpm_lookup_match__88))
          if ((0) == (lpm_match_0)) {
            // EP node  3640
            // BDD node 91:if ((Eq (w32 0) (ReadLSB w32 (w32 0) lpm_lookup_match__88))
            // EP node  4158
            // BDD node 92:packet_return_chunk(p:(w64 1250909225072), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 171) (Concat w88 (w8 171) (Concat w80 (w8 171) (Concat w72 (w8 171) (Concat w64 (w8 171) (Concat w56 (w8 171) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_3_4158_b6 = 171;
            const u8 hdr_3_4158_b7 = 171;
            const u8 hdr_3_4158_b8 = 171;
            const u8 hdr_3_4158_b9 = 171;
            const u8 hdr_3_4158_b10 = 171;
            const u8 hdr_3_4158_b11 = 171;
            hdr_3[6] = hdr_3_4158_b6;
            hdr_3[7] = hdr_3_4158_b7;
            hdr_3[8] = hdr_3_4158_b8;
            hdr_3[9] = hdr_3_4158_b9;
            hdr_3[10] = hdr_3_4158_b10;
            hdr_3[11] = hdr_3_4158_b11;
            // EP node  4390
            // BDD node 93:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          } else {
            // EP node  3641
            // BDD node 91:if ((Eq (w32 0) (ReadLSB w32 (w32 0) lpm_lookup_match__88))
            // EP node  3858
            // BDD node 95:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          }
        } else {
          // EP node  3362
          // BDD node 87:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) vector_data__75)))
          // EP node  4964
          // BDD node 99:FORWARD
          cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
        }
      }
    } else {
      // EP node  1611
      // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
      // EP node  1612
      // BDD node 84:vector_return(vector:(w64 1246614245376), index:(And w32 (ReadLSB w32 (w32 0) unrolled__0) (w32 65535)), value:(w64 1240162369536)[(w32 1)])
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    }
  }
  else if (bswap16(cpu_hdr->code_path) == 2) {
    // EP node  2059
    // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
    u8* hdr_6 = packet_consume(pkt, 14);
    // EP node  2060
    // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
    u8* hdr_7 = packet_consume(pkt, 20);
    // EP node  2061
    // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
    u8* hdr_8 = packet_consume(pkt, 4);
    // EP node  2062
    // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
    buffer_t value_2;
    state->vector_register_1249835474944.get((bswap32(cpu_hdr_extra->hash__69)) & (65535), value_2);
    // EP node  2063
    // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
    if ((((u32)value_2.get(0, 4)) != (bswap32(cpu_hdr_extra->hash__69))) & ((((now>>16) & 0xffffffffull) - ((u32)value_2.get(4, 4))) < (15258))) {
      // EP node  2064
      // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
      // EP node  2066
      // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    } else {
      // EP node  2065
      // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
      // EP node  4007
      // BDD node 100:vector_return(vector:(w64 1249835474944), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240104697856)[(Concat w64 (Extract w8 24 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w56 (Extract w8 16 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w48 (Extract w8 8 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (Concat w40 (Extract w8 0 (Extract w32 0 (LShr w64 (ReadLSB w64 (w32 0) next_time) (w64 16)))) (ReadLSB w32 (w32 0) hash__69)))))])
      buffer_t vector_register_1249835474944_value_0(8);
      vector_register_1249835474944_value_0[3] = bswap32(cpu_hdr_extra->hash__69) & 0xffull;
      vector_register_1249835474944_value_0[2] = (bswap32(cpu_hdr_extra->hash__69)>>8) & 0xffull;
      vector_register_1249835474944_value_0[1] = (bswap32(cpu_hdr_extra->hash__69)>>16) & 0xffull;
      vector_register_1249835474944_value_0[0] = (bswap32(cpu_hdr_extra->hash__69)>>24) & 0xffull;
      vector_register_1249835474944_value_0[7] = (now>>16) & 0xffull;
      vector_register_1249835474944_value_0[6] = (now>>24) & 0xffull;
      vector_register_1249835474944_value_0[5] = (now>>32) & 0xffull;
      vector_register_1249835474944_value_0[4] = (now>>40) & 0xffull;
      state->vector_register_1249835474944.put((bswap32(cpu_hdr_extra->hash__69)) & (65535), vector_register_1249835474944_value_0);
      // EP node  4159
      // BDD node 101:vector_borrow(vector:(w64 1247687987200), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), val_out:(w64 1649896587264)[ -> (w64 1240134057984)])
      u8 *vector_cell_2;
      libnf::vector_borrow(state->cpu_vector_1247687987200, (bswap32(cpu_hdr_extra->hash__69)) & (65535), (void **)&vector_cell_2);
      u32 vector_value_2 = *(u32 *)vector_cell_2;
      // EP node  4391
      // BDD node 102:if ((And (Ult (Sub w32 (ReadLSB w32 (w32 2) next_time) (ReadLSB w32 (w32 4) vector_data__70)) (w32 15258)) (Eq false (Eq (w32 14) (ReadLSB w32 (w32 0) vector_data__101))))
      if (((((now>>16) & 0xffffffffull) - ((u32)value_2.get(4, 4))) < (15258)) & ((14) != (vector_value_2))) {
        // EP node  4392
        // BDD node 102:if ((And (Ult (Sub w32 (ReadLSB w32 (w32 2) next_time) (ReadLSB w32 (w32 4) vector_data__70)) (w32 15258)) (Eq false (Eq (w32 14) (ReadLSB w32 (w32 0) vector_data__101))))
        // EP node  4715
        // BDD node 103:vector_return(vector:(w64 1247687987200), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240134057984)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__101))])
        vector_cell_2[0] = (u8)(((1) + (vector_value_2)));
        vector_cell_2[1] = (u8)(((1) + (vector_value_2))>>8);
        vector_cell_2[2] = (u8)(((1) + (vector_value_2))>>16);
        vector_cell_2[3] = (u8)(((1) + (vector_value_2))>>24);
        libnf::vector_return(state->cpu_vector_1247687987200, (bswap32(cpu_hdr_extra->hash__69)) & (65535), vector_cell_2);
        // EP node  4965
        // BDD node 104:vector_borrow(vector:(w64 1251982962688), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), val_out:(w64 1649980473344)[ -> (w64 1240152932352)])
        // EP node  5222
        // BDD node 105:vector_return(vector:(w64 1251982962688), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240152932352)[(Add w32 (ReadLSB w32 (w32 0) vector_data__104) (ZExt w32 (ReadMSB w16 (w32 258) packet_chunks)))])
        u8 *vector_cell_3;
        libnf::vector_borrow(state->cpu_vector_1251982962688, (bswap32(cpu_hdr_extra->hash__69)) & (65535), (void **)&vector_cell_3);
        u32 vector_value_3 = *(u32 *)vector_cell_3;
        vector_cell_3[0] = (u8)(((vector_value_3) + ((u16)(bswap16(*(u16*)(hdr_7 + 2))))));
        vector_cell_3[1] = (u8)(((vector_value_3) + ((u16)(bswap16(*(u16*)(hdr_7 + 2)))))>>8);
        vector_cell_3[2] = (u8)(((vector_value_3) + ((u16)(bswap16(*(u16*)(hdr_7 + 2)))))>>16);
        vector_cell_3[3] = (u8)(((vector_value_3) + ((u16)(bswap16(*(u16*)(hdr_7 + 2)))))>>24);
        libnf::vector_return(state->cpu_vector_1251982962688, (bswap32(cpu_hdr_extra->hash__69)) & (65535), vector_cell_3);
        // EP node  6308
        // BDD node 109:FORWARD
        cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
      } else {
        // EP node  4393
        // BDD node 102:if ((And (Ult (Sub w32 (ReadLSB w32 (w32 2) next_time) (ReadLSB w32 (w32 4) vector_data__70)) (w32 15258)) (Eq false (Eq (w32 14) (ReadLSB w32 (w32 0) vector_data__101))))
        // EP node  4880
        // BDD node 110:vector_return(vector:(w64 1247687987200), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240134057984)[(w32 1)])
        vector_cell_2[0] = 1;
        vector_cell_2[1] = 0;
        vector_cell_2[2] = 0;
        vector_cell_2[3] = 0;
        libnf::vector_return(state->cpu_vector_1247687987200, (bswap32(cpu_hdr_extra->hash__69)) & (65535), vector_cell_2);
        // EP node  5050
        // BDD node 111:vector_borrow(vector:(w64 1251982962688), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), val_out:(w64 1649980473344)[ -> (w64 1240152932352)])
        u8 *vector_cell_4;
        libnf::vector_borrow(state->cpu_vector_1251982962688, (bswap32(cpu_hdr_extra->hash__69)) & (65535), (void **)&vector_cell_4);
        u32 vector_value_4 = *(u32 *)vector_cell_4;
        // EP node  5397
        // BDD node 112:vector_return(vector:(w64 1251982962688), index:(And w32 (ReadLSB w32 (w32 0) hash__69) (w32 65535)), value:(w64 1240152932352)[(ZExt w32 (ReadMSB w16 (w32 258) packet_chunks))])
        vector_cell_4[0] = *(u8*)(hdr_7 + 3);
        vector_cell_4[1] = *(u8*)(hdr_7 + 2);
        vector_cell_4[2] = (u8)(((u16)(bswap16(*(u16*)(hdr_7 + 2))))>>16);
        vector_cell_4[3] = (u8)(((u16)(bswap16(*(u16*)(hdr_7 + 2))))>>24);
        libnf::vector_return(state->cpu_vector_1251982962688, (bswap32(cpu_hdr_extra->hash__69)) & (65535), vector_cell_4);
        // EP node  5574
        // BDD node 113:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) vector_data__101)))
        if ((0) != (vector_value_2)) {
          // EP node  5575
          // BDD node 113:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) vector_data__101)))
          // EP node  5756
          // BDD node 114:lpm_lookup(lpm:(w64 1240708677632), prefix:(w64 1650123079680)[(Concat w72 (Read w8 (w32 0) vector_data__111) (Concat w64 (Read w8 (w32 1) vector_data__111) (Concat w56 (Read w8 (w32 2) vector_data__111) (Concat w48 (Read w8 (w32 3) vector_data__111) (Concat w40 (Read w8 (w32 0) vector_data__101) (Concat w32 (Read w8 (w32 1) vector_data__101) (Concat w24 (Read w8 (w32 2) vector_data__101) (Concat w16 (Read w8 (w32 3) vector_data__101) (Read w8 (w32 265) packet_chunks))))))))) -> (Concat w72 (Read w8 (w32 0) vector_data__111) (Concat w64 (Read w8 (w32 1) vector_data__111) (Concat w56 (Read w8 (w32 2) vector_data__111) (Concat w48 (Read w8 (w32 3) vector_data__111) (Concat w40 (Read w8 (w32 0) vector_data__101) (Concat w32 (Read w8 (w32 1) vector_data__101) (Concat w24 (Read w8 (w32 2) vector_data__101) (Concat w16 (Read w8 (w32 3) vector_data__101) (Read w8 (w32 265) packet_chunks)))))))))], value_out:(w64 1649791729664)[(w32 2880154539) -> (ReadLSB w32 (w32 0) lpm_lookup_result__114)])
          buffer_t lpm_key_1(9);
          lpm_key_1[0] = *(u8*)(hdr_7 + 9);
          lpm_key_1[1] = (vector_value_2>>24) & 0xffull;
          lpm_key_1[2] = (vector_value_2>>16) & 0xffull;
          lpm_key_1[3] = (vector_value_2>>8) & 0xffull;
          lpm_key_1[4] = vector_value_2 & 0xffull;
          lpm_key_1[5] = (vector_value_4>>24) & 0xffull;
          lpm_key_1[6] = (vector_value_4>>16) & 0xffull;
          lpm_key_1[7] = (vector_value_4>>8) & 0xffull;
          lpm_key_1[8] = vector_value_4 & 0xffull;
          int lpm_value_1 = 0;
          int lpm_match_1 = libnf::lpm_lookup(state->cpu_lpm_1240708677632, lpm_key_1.data, &lpm_value_1);
          // EP node  6495
          // BDD node 117:if ((Eq (w32 0) (ReadLSB w32 (w32 0) lpm_lookup_match__114))
          if ((0) == (lpm_match_1)) {
            // EP node  6496
            // BDD node 117:if ((Eq (w32 0) (ReadLSB w32 (w32 0) lpm_lookup_match__114))
            // EP node  6785
            // BDD node 118:packet_return_chunk(p:(w64 1250909225072), the_chunk:(w64 1101424230400)[(Concat w112 (Read w8 (w32 13) packet_chunks) (Concat w104 (Read w8 (w32 12) packet_chunks) (Concat w96 (w8 171) (Concat w88 (w8 171) (Concat w80 (w8 171) (Concat w72 (w8 171) (Concat w64 (w8 171) (Concat w56 (w8 171) (ReadLSB w48 (w32 0) packet_chunks)))))))))])
            const u8 hdr_6_6785_b6 = 171;
            const u8 hdr_6_6785_b7 = 171;
            const u8 hdr_6_6785_b8 = 171;
            const u8 hdr_6_6785_b9 = 171;
            const u8 hdr_6_6785_b10 = 171;
            const u8 hdr_6_6785_b11 = 171;
            hdr_6[6] = hdr_6_6785_b6;
            hdr_6[7] = hdr_6_6785_b7;
            hdr_6[8] = hdr_6_6785_b8;
            hdr_6[9] = hdr_6_6785_b9;
            hdr_6[10] = hdr_6_6785_b10;
            hdr_6[11] = hdr_6_6785_b11;
            // EP node  6982
            // BDD node 119:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          } else {
            // EP node  6497
            // BDD node 117:if ((Eq (w32 0) (ReadLSB w32 (w32 0) lpm_lookup_match__114))
            // EP node  7082
            // BDD node 121:FORWARD
            cpu_hdr->egress_dev = bswap16(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull);
          }
        } else {
          // EP node  5576
          // BDD node 113:if ((Eq false (Eq (w32 0) (ReadLSB w32 (w32 0) vector_data__101)))
          // EP node  6687
          // BDD node 125:FORWARD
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
