#include <sycon/sycon.h>
#include <sycon/libnf.h>

using namespace sycon;

struct state_t : public nf_state_t {
  IngressPortToNFDev ingress_port_to_nf_dev;
  ForwardingTbl forwarding_tbl;
  VectorRegister vector_register_1249835474944;
  VectorRegister vector_register_1247687987200;
  VectorRegister vector_register_1251982962688;
  VectorRegister vector_register_1248761733120;
  VectorRegister vector_register_1246614245376;
  VectorRegister vector_register_1253056708608;
  LPM lpm_1240708677632;
  LPM lpm_1240373133312;

  state_t()
    : ingress_port_to_nf_dev(),
      forwarding_tbl(),
      vector_register_1249835474944("vector_register_1249835474944",{"Ingress.vector_register_1249835474944_0",}),
      vector_register_1247687987200("vector_register_1247687987200",{"Ingress.vector_register_1247687987200_0",}),
      vector_register_1251982962688("vector_register_1251982962688",{"Ingress.vector_register_1251982962688_0",}),
      vector_register_1248761733120("vector_register_1248761733120",{"Ingress.vector_register_1248761733120_0",}),
      vector_register_1246614245376("vector_register_1246614245376",{"Ingress.vector_register_1246614245376_0",}),
      vector_register_1253056708608("vector_register_1253056708608",{"Ingress.vector_register_1253056708608_0",}),
      lpm_1240708677632("lpm_1240708677632","Ingress.lpm_1240708677632"),
      lpm_1240373133312("lpm_1240373133312","Ingress.lpm_1240373133312")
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
  // Module DataplaneVectorRegisterAllocate
  // BDD node 2:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447440)[(w64 0) -> (w64 1251982962688)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 3:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447448)[(w64 0) -> (w64 1248761733120)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 4:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447456)[(w64 0) -> (w64 1246614245376)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 5:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1244265447464)[(w64 0) -> (w64 1253056708608)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 6:lpm_allocate(capacity:(w32 28), key_size:(w32 9), lpm_out:(w64 1244265447472)[(w64 0) -> (w64 1240708677632)])
  // Module DataplaneLPMAllocate
  // BDD node 7:lpm_allocate(capacity:(w32 28), key_size:(w32 9), lpm_out:(w64 1244265447480)[(w64 0) -> (w64 1240373133312)])
  // Module DataplaneLPMAllocate
  // BDD node 8:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903104)[(w72 4294967302) -> (w72 4294967302)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_0(9);
  lpm_1240708677632_prefix_0[0] = 6;
  lpm_1240708677632_prefix_0[1] = 0;
  lpm_1240708677632_prefix_0[2] = 0;
  lpm_1240708677632_prefix_0[3] = 0;
  lpm_1240708677632_prefix_0[4] = 1;
  lpm_1240708677632_prefix_0[5] = 0;
  lpm_1240708677632_prefix_0[6] = 0;
  lpm_1240708677632_prefix_0[7] = 0;
  lpm_1240708677632_prefix_0[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_0, 57, 1);
  // BDD node 9:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903104)[(w72 4294967302) -> (w72 4294967302)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_0(9);
  lpm_1240373133312_prefix_0[0] = 6;
  lpm_1240373133312_prefix_0[1] = 0;
  lpm_1240373133312_prefix_0[2] = 0;
  lpm_1240373133312_prefix_0[3] = 0;
  lpm_1240373133312_prefix_0[4] = 1;
  lpm_1240373133312_prefix_0[5] = 0;
  lpm_1240373133312_prefix_0[6] = 0;
  lpm_1240373133312_prefix_0[7] = 0;
  lpm_1240373133312_prefix_0[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_0, 57, 1);
  // BDD node 10:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903113)[(w72 8589934598) -> (w72 8589934598)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_1(9);
  lpm_1240708677632_prefix_1[0] = 6;
  lpm_1240708677632_prefix_1[1] = 0;
  lpm_1240708677632_prefix_1[2] = 0;
  lpm_1240708677632_prefix_1[3] = 0;
  lpm_1240708677632_prefix_1[4] = 2;
  lpm_1240708677632_prefix_1[5] = 0;
  lpm_1240708677632_prefix_1[6] = 0;
  lpm_1240708677632_prefix_1[7] = 0;
  lpm_1240708677632_prefix_1[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_1, 57, 1);
  // BDD node 11:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903113)[(w72 8589934598) -> (w72 8589934598)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_1(9);
  lpm_1240373133312_prefix_1[0] = 6;
  lpm_1240373133312_prefix_1[1] = 0;
  lpm_1240373133312_prefix_1[2] = 0;
  lpm_1240373133312_prefix_1[3] = 0;
  lpm_1240373133312_prefix_1[4] = 2;
  lpm_1240373133312_prefix_1[5] = 0;
  lpm_1240373133312_prefix_1[6] = 0;
  lpm_1240373133312_prefix_1[7] = 0;
  lpm_1240373133312_prefix_1[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_1, 57, 1);
  // BDD node 12:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903122)[(w72 12884901894) -> (w72 12884901894)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_2(9);
  lpm_1240708677632_prefix_2[0] = 6;
  lpm_1240708677632_prefix_2[1] = 0;
  lpm_1240708677632_prefix_2[2] = 0;
  lpm_1240708677632_prefix_2[3] = 0;
  lpm_1240708677632_prefix_2[4] = 3;
  lpm_1240708677632_prefix_2[5] = 0;
  lpm_1240708677632_prefix_2[6] = 0;
  lpm_1240708677632_prefix_2[7] = 0;
  lpm_1240708677632_prefix_2[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_2, 57, 1);
  // BDD node 13:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903122)[(w72 12884901894) -> (w72 12884901894)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_2(9);
  lpm_1240373133312_prefix_2[0] = 6;
  lpm_1240373133312_prefix_2[1] = 0;
  lpm_1240373133312_prefix_2[2] = 0;
  lpm_1240373133312_prefix_2[3] = 0;
  lpm_1240373133312_prefix_2[4] = 3;
  lpm_1240373133312_prefix_2[5] = 0;
  lpm_1240373133312_prefix_2[6] = 0;
  lpm_1240373133312_prefix_2[7] = 0;
  lpm_1240373133312_prefix_2[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_2, 57, 1);
  // BDD node 14:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903131)[(w72 17179869190) -> (w72 17179869190)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_3(9);
  lpm_1240708677632_prefix_3[0] = 6;
  lpm_1240708677632_prefix_3[1] = 0;
  lpm_1240708677632_prefix_3[2] = 0;
  lpm_1240708677632_prefix_3[3] = 0;
  lpm_1240708677632_prefix_3[4] = 4;
  lpm_1240708677632_prefix_3[5] = 0;
  lpm_1240708677632_prefix_3[6] = 0;
  lpm_1240708677632_prefix_3[7] = 0;
  lpm_1240708677632_prefix_3[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_3, 57, 1);
  // BDD node 15:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903131)[(w72 17179869190) -> (w72 17179869190)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_3(9);
  lpm_1240373133312_prefix_3[0] = 6;
  lpm_1240373133312_prefix_3[1] = 0;
  lpm_1240373133312_prefix_3[2] = 0;
  lpm_1240373133312_prefix_3[3] = 0;
  lpm_1240373133312_prefix_3[4] = 4;
  lpm_1240373133312_prefix_3[5] = 0;
  lpm_1240373133312_prefix_3[6] = 0;
  lpm_1240373133312_prefix_3[7] = 0;
  lpm_1240373133312_prefix_3[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_3, 57, 1);
  // BDD node 16:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903140)[(w72 21474836486) -> (w72 21474836486)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_4(9);
  lpm_1240708677632_prefix_4[0] = 6;
  lpm_1240708677632_prefix_4[1] = 0;
  lpm_1240708677632_prefix_4[2] = 0;
  lpm_1240708677632_prefix_4[3] = 0;
  lpm_1240708677632_prefix_4[4] = 5;
  lpm_1240708677632_prefix_4[5] = 0;
  lpm_1240708677632_prefix_4[6] = 0;
  lpm_1240708677632_prefix_4[7] = 0;
  lpm_1240708677632_prefix_4[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_4, 57, 1);
  // BDD node 17:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903140)[(w72 21474836486) -> (w72 21474836486)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_4(9);
  lpm_1240373133312_prefix_4[0] = 6;
  lpm_1240373133312_prefix_4[1] = 0;
  lpm_1240373133312_prefix_4[2] = 0;
  lpm_1240373133312_prefix_4[3] = 0;
  lpm_1240373133312_prefix_4[4] = 5;
  lpm_1240373133312_prefix_4[5] = 0;
  lpm_1240373133312_prefix_4[6] = 0;
  lpm_1240373133312_prefix_4[7] = 0;
  lpm_1240373133312_prefix_4[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_4, 57, 1);
  // BDD node 18:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903149)[(w72 25769803782) -> (w72 25769803782)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_5(9);
  lpm_1240708677632_prefix_5[0] = 6;
  lpm_1240708677632_prefix_5[1] = 0;
  lpm_1240708677632_prefix_5[2] = 0;
  lpm_1240708677632_prefix_5[3] = 0;
  lpm_1240708677632_prefix_5[4] = 6;
  lpm_1240708677632_prefix_5[5] = 0;
  lpm_1240708677632_prefix_5[6] = 0;
  lpm_1240708677632_prefix_5[7] = 0;
  lpm_1240708677632_prefix_5[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_5, 57, 1);
  // BDD node 19:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903149)[(w72 25769803782) -> (w72 25769803782)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_5(9);
  lpm_1240373133312_prefix_5[0] = 6;
  lpm_1240373133312_prefix_5[1] = 0;
  lpm_1240373133312_prefix_5[2] = 0;
  lpm_1240373133312_prefix_5[3] = 0;
  lpm_1240373133312_prefix_5[4] = 6;
  lpm_1240373133312_prefix_5[5] = 0;
  lpm_1240373133312_prefix_5[6] = 0;
  lpm_1240373133312_prefix_5[7] = 0;
  lpm_1240373133312_prefix_5[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_5, 57, 1);
  // BDD node 20:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903158)[(w72 30064771078) -> (w72 30064771078)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_6(9);
  lpm_1240708677632_prefix_6[0] = 6;
  lpm_1240708677632_prefix_6[1] = 0;
  lpm_1240708677632_prefix_6[2] = 0;
  lpm_1240708677632_prefix_6[3] = 0;
  lpm_1240708677632_prefix_6[4] = 7;
  lpm_1240708677632_prefix_6[5] = 0;
  lpm_1240708677632_prefix_6[6] = 0;
  lpm_1240708677632_prefix_6[7] = 0;
  lpm_1240708677632_prefix_6[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_6, 57, 1);
  // BDD node 21:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903158)[(w72 30064771078) -> (w72 30064771078)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_6(9);
  lpm_1240373133312_prefix_6[0] = 6;
  lpm_1240373133312_prefix_6[1] = 0;
  lpm_1240373133312_prefix_6[2] = 0;
  lpm_1240373133312_prefix_6[3] = 0;
  lpm_1240373133312_prefix_6[4] = 7;
  lpm_1240373133312_prefix_6[5] = 0;
  lpm_1240373133312_prefix_6[6] = 0;
  lpm_1240373133312_prefix_6[7] = 0;
  lpm_1240373133312_prefix_6[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_6, 57, 1);
  // BDD node 22:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903167)[(w72 34359738374) -> (w72 34359738374)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_7(9);
  lpm_1240708677632_prefix_7[0] = 6;
  lpm_1240708677632_prefix_7[1] = 0;
  lpm_1240708677632_prefix_7[2] = 0;
  lpm_1240708677632_prefix_7[3] = 0;
  lpm_1240708677632_prefix_7[4] = 8;
  lpm_1240708677632_prefix_7[5] = 0;
  lpm_1240708677632_prefix_7[6] = 0;
  lpm_1240708677632_prefix_7[7] = 0;
  lpm_1240708677632_prefix_7[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_7, 57, 1);
  // BDD node 23:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903167)[(w72 34359738374) -> (w72 34359738374)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_7(9);
  lpm_1240373133312_prefix_7[0] = 6;
  lpm_1240373133312_prefix_7[1] = 0;
  lpm_1240373133312_prefix_7[2] = 0;
  lpm_1240373133312_prefix_7[3] = 0;
  lpm_1240373133312_prefix_7[4] = 8;
  lpm_1240373133312_prefix_7[5] = 0;
  lpm_1240373133312_prefix_7[6] = 0;
  lpm_1240373133312_prefix_7[7] = 0;
  lpm_1240373133312_prefix_7[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_7, 57, 1);
  // BDD node 24:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903176)[(w72 38654705670) -> (w72 38654705670)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_8(9);
  lpm_1240708677632_prefix_8[0] = 6;
  lpm_1240708677632_prefix_8[1] = 0;
  lpm_1240708677632_prefix_8[2] = 0;
  lpm_1240708677632_prefix_8[3] = 0;
  lpm_1240708677632_prefix_8[4] = 9;
  lpm_1240708677632_prefix_8[5] = 0;
  lpm_1240708677632_prefix_8[6] = 0;
  lpm_1240708677632_prefix_8[7] = 0;
  lpm_1240708677632_prefix_8[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_8, 57, 1);
  // BDD node 25:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903176)[(w72 38654705670) -> (w72 38654705670)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_8(9);
  lpm_1240373133312_prefix_8[0] = 6;
  lpm_1240373133312_prefix_8[1] = 0;
  lpm_1240373133312_prefix_8[2] = 0;
  lpm_1240373133312_prefix_8[3] = 0;
  lpm_1240373133312_prefix_8[4] = 9;
  lpm_1240373133312_prefix_8[5] = 0;
  lpm_1240373133312_prefix_8[6] = 0;
  lpm_1240373133312_prefix_8[7] = 0;
  lpm_1240373133312_prefix_8[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_8, 57, 1);
  // BDD node 26:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903185)[(w72 42949672966) -> (w72 42949672966)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_9(9);
  lpm_1240708677632_prefix_9[0] = 6;
  lpm_1240708677632_prefix_9[1] = 0;
  lpm_1240708677632_prefix_9[2] = 0;
  lpm_1240708677632_prefix_9[3] = 0;
  lpm_1240708677632_prefix_9[4] = 10;
  lpm_1240708677632_prefix_9[5] = 0;
  lpm_1240708677632_prefix_9[6] = 0;
  lpm_1240708677632_prefix_9[7] = 0;
  lpm_1240708677632_prefix_9[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_9, 57, 1);
  // BDD node 27:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903185)[(w72 42949672966) -> (w72 42949672966)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_9(9);
  lpm_1240373133312_prefix_9[0] = 6;
  lpm_1240373133312_prefix_9[1] = 0;
  lpm_1240373133312_prefix_9[2] = 0;
  lpm_1240373133312_prefix_9[3] = 0;
  lpm_1240373133312_prefix_9[4] = 10;
  lpm_1240373133312_prefix_9[5] = 0;
  lpm_1240373133312_prefix_9[6] = 0;
  lpm_1240373133312_prefix_9[7] = 0;
  lpm_1240373133312_prefix_9[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_9, 57, 1);
  // BDD node 28:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903194)[(w72 47244640262) -> (w72 47244640262)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_10(9);
  lpm_1240708677632_prefix_10[0] = 6;
  lpm_1240708677632_prefix_10[1] = 0;
  lpm_1240708677632_prefix_10[2] = 0;
  lpm_1240708677632_prefix_10[3] = 0;
  lpm_1240708677632_prefix_10[4] = 11;
  lpm_1240708677632_prefix_10[5] = 0;
  lpm_1240708677632_prefix_10[6] = 0;
  lpm_1240708677632_prefix_10[7] = 0;
  lpm_1240708677632_prefix_10[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_10, 57, 1);
  // BDD node 29:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903194)[(w72 47244640262) -> (w72 47244640262)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_10(9);
  lpm_1240373133312_prefix_10[0] = 6;
  lpm_1240373133312_prefix_10[1] = 0;
  lpm_1240373133312_prefix_10[2] = 0;
  lpm_1240373133312_prefix_10[3] = 0;
  lpm_1240373133312_prefix_10[4] = 11;
  lpm_1240373133312_prefix_10[5] = 0;
  lpm_1240373133312_prefix_10[6] = 0;
  lpm_1240373133312_prefix_10[7] = 0;
  lpm_1240373133312_prefix_10[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_10, 57, 1);
  // BDD node 30:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903203)[(w72 51539607558) -> (w72 51539607558)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_11(9);
  lpm_1240708677632_prefix_11[0] = 6;
  lpm_1240708677632_prefix_11[1] = 0;
  lpm_1240708677632_prefix_11[2] = 0;
  lpm_1240708677632_prefix_11[3] = 0;
  lpm_1240708677632_prefix_11[4] = 12;
  lpm_1240708677632_prefix_11[5] = 0;
  lpm_1240708677632_prefix_11[6] = 0;
  lpm_1240708677632_prefix_11[7] = 0;
  lpm_1240708677632_prefix_11[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_11, 57, 1);
  // BDD node 31:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903203)[(w72 51539607558) -> (w72 51539607558)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_11(9);
  lpm_1240373133312_prefix_11[0] = 6;
  lpm_1240373133312_prefix_11[1] = 0;
  lpm_1240373133312_prefix_11[2] = 0;
  lpm_1240373133312_prefix_11[3] = 0;
  lpm_1240373133312_prefix_11[4] = 12;
  lpm_1240373133312_prefix_11[5] = 0;
  lpm_1240373133312_prefix_11[6] = 0;
  lpm_1240373133312_prefix_11[7] = 0;
  lpm_1240373133312_prefix_11[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_11, 57, 1);
  // BDD node 32:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903212)[(w72 55834574854) -> (w72 55834574854)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_12(9);
  lpm_1240708677632_prefix_12[0] = 6;
  lpm_1240708677632_prefix_12[1] = 0;
  lpm_1240708677632_prefix_12[2] = 0;
  lpm_1240708677632_prefix_12[3] = 0;
  lpm_1240708677632_prefix_12[4] = 13;
  lpm_1240708677632_prefix_12[5] = 0;
  lpm_1240708677632_prefix_12[6] = 0;
  lpm_1240708677632_prefix_12[7] = 0;
  lpm_1240708677632_prefix_12[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_12, 57, 1);
  // BDD node 33:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903212)[(w72 55834574854) -> (w72 55834574854)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_12(9);
  lpm_1240373133312_prefix_12[0] = 6;
  lpm_1240373133312_prefix_12[1] = 0;
  lpm_1240373133312_prefix_12[2] = 0;
  lpm_1240373133312_prefix_12[3] = 0;
  lpm_1240373133312_prefix_12[4] = 13;
  lpm_1240373133312_prefix_12[5] = 0;
  lpm_1240373133312_prefix_12[6] = 0;
  lpm_1240373133312_prefix_12[7] = 0;
  lpm_1240373133312_prefix_12[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_12, 57, 1);
  // BDD node 34:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903221)[(w72 60129542150) -> (w72 60129542150)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_13(9);
  lpm_1240708677632_prefix_13[0] = 6;
  lpm_1240708677632_prefix_13[1] = 0;
  lpm_1240708677632_prefix_13[2] = 0;
  lpm_1240708677632_prefix_13[3] = 0;
  lpm_1240708677632_prefix_13[4] = 14;
  lpm_1240708677632_prefix_13[5] = 0;
  lpm_1240708677632_prefix_13[6] = 0;
  lpm_1240708677632_prefix_13[7] = 0;
  lpm_1240708677632_prefix_13[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_13, 57, 1);
  // BDD node 35:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903221)[(w72 60129542150) -> (w72 60129542150)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_13(9);
  lpm_1240373133312_prefix_13[0] = 6;
  lpm_1240373133312_prefix_13[1] = 0;
  lpm_1240373133312_prefix_13[2] = 0;
  lpm_1240373133312_prefix_13[3] = 0;
  lpm_1240373133312_prefix_13[4] = 14;
  lpm_1240373133312_prefix_13[5] = 0;
  lpm_1240373133312_prefix_13[6] = 0;
  lpm_1240373133312_prefix_13[7] = 0;
  lpm_1240373133312_prefix_13[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_13, 57, 1);
  // BDD node 36:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903230)[(w72 4294967313) -> (w72 4294967313)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_14(9);
  lpm_1240708677632_prefix_14[0] = 17;
  lpm_1240708677632_prefix_14[1] = 0;
  lpm_1240708677632_prefix_14[2] = 0;
  lpm_1240708677632_prefix_14[3] = 0;
  lpm_1240708677632_prefix_14[4] = 1;
  lpm_1240708677632_prefix_14[5] = 0;
  lpm_1240708677632_prefix_14[6] = 0;
  lpm_1240708677632_prefix_14[7] = 0;
  lpm_1240708677632_prefix_14[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_14, 57, 1);
  // BDD node 37:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903230)[(w72 4294967313) -> (w72 4294967313)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_14(9);
  lpm_1240373133312_prefix_14[0] = 17;
  lpm_1240373133312_prefix_14[1] = 0;
  lpm_1240373133312_prefix_14[2] = 0;
  lpm_1240373133312_prefix_14[3] = 0;
  lpm_1240373133312_prefix_14[4] = 1;
  lpm_1240373133312_prefix_14[5] = 0;
  lpm_1240373133312_prefix_14[6] = 0;
  lpm_1240373133312_prefix_14[7] = 0;
  lpm_1240373133312_prefix_14[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_14, 57, 1);
  // BDD node 38:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903239)[(w72 8589934609) -> (w72 8589934609)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_15(9);
  lpm_1240708677632_prefix_15[0] = 17;
  lpm_1240708677632_prefix_15[1] = 0;
  lpm_1240708677632_prefix_15[2] = 0;
  lpm_1240708677632_prefix_15[3] = 0;
  lpm_1240708677632_prefix_15[4] = 2;
  lpm_1240708677632_prefix_15[5] = 0;
  lpm_1240708677632_prefix_15[6] = 0;
  lpm_1240708677632_prefix_15[7] = 0;
  lpm_1240708677632_prefix_15[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_15, 57, 1);
  // BDD node 39:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903239)[(w72 8589934609) -> (w72 8589934609)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_15(9);
  lpm_1240373133312_prefix_15[0] = 17;
  lpm_1240373133312_prefix_15[1] = 0;
  lpm_1240373133312_prefix_15[2] = 0;
  lpm_1240373133312_prefix_15[3] = 0;
  lpm_1240373133312_prefix_15[4] = 2;
  lpm_1240373133312_prefix_15[5] = 0;
  lpm_1240373133312_prefix_15[6] = 0;
  lpm_1240373133312_prefix_15[7] = 0;
  lpm_1240373133312_prefix_15[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_15, 57, 1);
  // BDD node 40:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903248)[(w72 12884901905) -> (w72 12884901905)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_16(9);
  lpm_1240708677632_prefix_16[0] = 17;
  lpm_1240708677632_prefix_16[1] = 0;
  lpm_1240708677632_prefix_16[2] = 0;
  lpm_1240708677632_prefix_16[3] = 0;
  lpm_1240708677632_prefix_16[4] = 3;
  lpm_1240708677632_prefix_16[5] = 0;
  lpm_1240708677632_prefix_16[6] = 0;
  lpm_1240708677632_prefix_16[7] = 0;
  lpm_1240708677632_prefix_16[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_16, 57, 1);
  // BDD node 41:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903248)[(w72 12884901905) -> (w72 12884901905)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_16(9);
  lpm_1240373133312_prefix_16[0] = 17;
  lpm_1240373133312_prefix_16[1] = 0;
  lpm_1240373133312_prefix_16[2] = 0;
  lpm_1240373133312_prefix_16[3] = 0;
  lpm_1240373133312_prefix_16[4] = 3;
  lpm_1240373133312_prefix_16[5] = 0;
  lpm_1240373133312_prefix_16[6] = 0;
  lpm_1240373133312_prefix_16[7] = 0;
  lpm_1240373133312_prefix_16[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_16, 57, 1);
  // BDD node 42:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903257)[(w72 17179869201) -> (w72 17179869201)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_17(9);
  lpm_1240708677632_prefix_17[0] = 17;
  lpm_1240708677632_prefix_17[1] = 0;
  lpm_1240708677632_prefix_17[2] = 0;
  lpm_1240708677632_prefix_17[3] = 0;
  lpm_1240708677632_prefix_17[4] = 4;
  lpm_1240708677632_prefix_17[5] = 0;
  lpm_1240708677632_prefix_17[6] = 0;
  lpm_1240708677632_prefix_17[7] = 0;
  lpm_1240708677632_prefix_17[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_17, 57, 1);
  // BDD node 43:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903257)[(w72 17179869201) -> (w72 17179869201)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_17(9);
  lpm_1240373133312_prefix_17[0] = 17;
  lpm_1240373133312_prefix_17[1] = 0;
  lpm_1240373133312_prefix_17[2] = 0;
  lpm_1240373133312_prefix_17[3] = 0;
  lpm_1240373133312_prefix_17[4] = 4;
  lpm_1240373133312_prefix_17[5] = 0;
  lpm_1240373133312_prefix_17[6] = 0;
  lpm_1240373133312_prefix_17[7] = 0;
  lpm_1240373133312_prefix_17[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_17, 57, 1);
  // BDD node 44:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903266)[(w72 21474836497) -> (w72 21474836497)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_18(9);
  lpm_1240708677632_prefix_18[0] = 17;
  lpm_1240708677632_prefix_18[1] = 0;
  lpm_1240708677632_prefix_18[2] = 0;
  lpm_1240708677632_prefix_18[3] = 0;
  lpm_1240708677632_prefix_18[4] = 5;
  lpm_1240708677632_prefix_18[5] = 0;
  lpm_1240708677632_prefix_18[6] = 0;
  lpm_1240708677632_prefix_18[7] = 0;
  lpm_1240708677632_prefix_18[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_18, 57, 1);
  // BDD node 45:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903266)[(w72 21474836497) -> (w72 21474836497)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_18(9);
  lpm_1240373133312_prefix_18[0] = 17;
  lpm_1240373133312_prefix_18[1] = 0;
  lpm_1240373133312_prefix_18[2] = 0;
  lpm_1240373133312_prefix_18[3] = 0;
  lpm_1240373133312_prefix_18[4] = 5;
  lpm_1240373133312_prefix_18[5] = 0;
  lpm_1240373133312_prefix_18[6] = 0;
  lpm_1240373133312_prefix_18[7] = 0;
  lpm_1240373133312_prefix_18[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_18, 57, 1);
  // BDD node 46:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903275)[(w72 25769803793) -> (w72 25769803793)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_19(9);
  lpm_1240708677632_prefix_19[0] = 17;
  lpm_1240708677632_prefix_19[1] = 0;
  lpm_1240708677632_prefix_19[2] = 0;
  lpm_1240708677632_prefix_19[3] = 0;
  lpm_1240708677632_prefix_19[4] = 6;
  lpm_1240708677632_prefix_19[5] = 0;
  lpm_1240708677632_prefix_19[6] = 0;
  lpm_1240708677632_prefix_19[7] = 0;
  lpm_1240708677632_prefix_19[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_19, 57, 1);
  // BDD node 47:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903275)[(w72 25769803793) -> (w72 25769803793)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_19(9);
  lpm_1240373133312_prefix_19[0] = 17;
  lpm_1240373133312_prefix_19[1] = 0;
  lpm_1240373133312_prefix_19[2] = 0;
  lpm_1240373133312_prefix_19[3] = 0;
  lpm_1240373133312_prefix_19[4] = 6;
  lpm_1240373133312_prefix_19[5] = 0;
  lpm_1240373133312_prefix_19[6] = 0;
  lpm_1240373133312_prefix_19[7] = 0;
  lpm_1240373133312_prefix_19[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_19, 57, 1);
  // BDD node 48:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903284)[(w72 30064771089) -> (w72 30064771089)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_20(9);
  lpm_1240708677632_prefix_20[0] = 17;
  lpm_1240708677632_prefix_20[1] = 0;
  lpm_1240708677632_prefix_20[2] = 0;
  lpm_1240708677632_prefix_20[3] = 0;
  lpm_1240708677632_prefix_20[4] = 7;
  lpm_1240708677632_prefix_20[5] = 0;
  lpm_1240708677632_prefix_20[6] = 0;
  lpm_1240708677632_prefix_20[7] = 0;
  lpm_1240708677632_prefix_20[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_20, 57, 1);
  // BDD node 49:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903284)[(w72 30064771089) -> (w72 30064771089)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_20(9);
  lpm_1240373133312_prefix_20[0] = 17;
  lpm_1240373133312_prefix_20[1] = 0;
  lpm_1240373133312_prefix_20[2] = 0;
  lpm_1240373133312_prefix_20[3] = 0;
  lpm_1240373133312_prefix_20[4] = 7;
  lpm_1240373133312_prefix_20[5] = 0;
  lpm_1240373133312_prefix_20[6] = 0;
  lpm_1240373133312_prefix_20[7] = 0;
  lpm_1240373133312_prefix_20[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_20, 57, 1);
  // BDD node 50:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903293)[(w72 34359738385) -> (w72 34359738385)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_21(9);
  lpm_1240708677632_prefix_21[0] = 17;
  lpm_1240708677632_prefix_21[1] = 0;
  lpm_1240708677632_prefix_21[2] = 0;
  lpm_1240708677632_prefix_21[3] = 0;
  lpm_1240708677632_prefix_21[4] = 8;
  lpm_1240708677632_prefix_21[5] = 0;
  lpm_1240708677632_prefix_21[6] = 0;
  lpm_1240708677632_prefix_21[7] = 0;
  lpm_1240708677632_prefix_21[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_21, 57, 1);
  // BDD node 51:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903293)[(w72 34359738385) -> (w72 34359738385)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_21(9);
  lpm_1240373133312_prefix_21[0] = 17;
  lpm_1240373133312_prefix_21[1] = 0;
  lpm_1240373133312_prefix_21[2] = 0;
  lpm_1240373133312_prefix_21[3] = 0;
  lpm_1240373133312_prefix_21[4] = 8;
  lpm_1240373133312_prefix_21[5] = 0;
  lpm_1240373133312_prefix_21[6] = 0;
  lpm_1240373133312_prefix_21[7] = 0;
  lpm_1240373133312_prefix_21[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_21, 57, 1);
  // BDD node 52:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903302)[(w72 38654705681) -> (w72 38654705681)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_22(9);
  lpm_1240708677632_prefix_22[0] = 17;
  lpm_1240708677632_prefix_22[1] = 0;
  lpm_1240708677632_prefix_22[2] = 0;
  lpm_1240708677632_prefix_22[3] = 0;
  lpm_1240708677632_prefix_22[4] = 9;
  lpm_1240708677632_prefix_22[5] = 0;
  lpm_1240708677632_prefix_22[6] = 0;
  lpm_1240708677632_prefix_22[7] = 0;
  lpm_1240708677632_prefix_22[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_22, 57, 1);
  // BDD node 53:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903302)[(w72 38654705681) -> (w72 38654705681)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_22(9);
  lpm_1240373133312_prefix_22[0] = 17;
  lpm_1240373133312_prefix_22[1] = 0;
  lpm_1240373133312_prefix_22[2] = 0;
  lpm_1240373133312_prefix_22[3] = 0;
  lpm_1240373133312_prefix_22[4] = 9;
  lpm_1240373133312_prefix_22[5] = 0;
  lpm_1240373133312_prefix_22[6] = 0;
  lpm_1240373133312_prefix_22[7] = 0;
  lpm_1240373133312_prefix_22[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_22, 57, 1);
  // BDD node 54:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903311)[(w72 42949672977) -> (w72 42949672977)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_23(9);
  lpm_1240708677632_prefix_23[0] = 17;
  lpm_1240708677632_prefix_23[1] = 0;
  lpm_1240708677632_prefix_23[2] = 0;
  lpm_1240708677632_prefix_23[3] = 0;
  lpm_1240708677632_prefix_23[4] = 10;
  lpm_1240708677632_prefix_23[5] = 0;
  lpm_1240708677632_prefix_23[6] = 0;
  lpm_1240708677632_prefix_23[7] = 0;
  lpm_1240708677632_prefix_23[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_23, 57, 1);
  // BDD node 55:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903311)[(w72 42949672977) -> (w72 42949672977)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_23(9);
  lpm_1240373133312_prefix_23[0] = 17;
  lpm_1240373133312_prefix_23[1] = 0;
  lpm_1240373133312_prefix_23[2] = 0;
  lpm_1240373133312_prefix_23[3] = 0;
  lpm_1240373133312_prefix_23[4] = 10;
  lpm_1240373133312_prefix_23[5] = 0;
  lpm_1240373133312_prefix_23[6] = 0;
  lpm_1240373133312_prefix_23[7] = 0;
  lpm_1240373133312_prefix_23[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_23, 57, 1);
  // BDD node 56:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903320)[(w72 47244640273) -> (w72 47244640273)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_24(9);
  lpm_1240708677632_prefix_24[0] = 17;
  lpm_1240708677632_prefix_24[1] = 0;
  lpm_1240708677632_prefix_24[2] = 0;
  lpm_1240708677632_prefix_24[3] = 0;
  lpm_1240708677632_prefix_24[4] = 11;
  lpm_1240708677632_prefix_24[5] = 0;
  lpm_1240708677632_prefix_24[6] = 0;
  lpm_1240708677632_prefix_24[7] = 0;
  lpm_1240708677632_prefix_24[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_24, 57, 1);
  // BDD node 57:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903320)[(w72 47244640273) -> (w72 47244640273)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_24(9);
  lpm_1240373133312_prefix_24[0] = 17;
  lpm_1240373133312_prefix_24[1] = 0;
  lpm_1240373133312_prefix_24[2] = 0;
  lpm_1240373133312_prefix_24[3] = 0;
  lpm_1240373133312_prefix_24[4] = 11;
  lpm_1240373133312_prefix_24[5] = 0;
  lpm_1240373133312_prefix_24[6] = 0;
  lpm_1240373133312_prefix_24[7] = 0;
  lpm_1240373133312_prefix_24[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_24, 57, 1);
  // BDD node 58:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903329)[(w72 51539607569) -> (w72 51539607569)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_25(9);
  lpm_1240708677632_prefix_25[0] = 17;
  lpm_1240708677632_prefix_25[1] = 0;
  lpm_1240708677632_prefix_25[2] = 0;
  lpm_1240708677632_prefix_25[3] = 0;
  lpm_1240708677632_prefix_25[4] = 12;
  lpm_1240708677632_prefix_25[5] = 0;
  lpm_1240708677632_prefix_25[6] = 0;
  lpm_1240708677632_prefix_25[7] = 0;
  lpm_1240708677632_prefix_25[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_25, 57, 1);
  // BDD node 59:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903329)[(w72 51539607569) -> (w72 51539607569)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_25(9);
  lpm_1240373133312_prefix_25[0] = 17;
  lpm_1240373133312_prefix_25[1] = 0;
  lpm_1240373133312_prefix_25[2] = 0;
  lpm_1240373133312_prefix_25[3] = 0;
  lpm_1240373133312_prefix_25[4] = 12;
  lpm_1240373133312_prefix_25[5] = 0;
  lpm_1240373133312_prefix_25[6] = 0;
  lpm_1240373133312_prefix_25[7] = 0;
  lpm_1240373133312_prefix_25[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_25, 57, 1);
  // BDD node 60:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903338)[(w72 55834574865) -> (w72 55834574865)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_26(9);
  lpm_1240708677632_prefix_26[0] = 17;
  lpm_1240708677632_prefix_26[1] = 0;
  lpm_1240708677632_prefix_26[2] = 0;
  lpm_1240708677632_prefix_26[3] = 0;
  lpm_1240708677632_prefix_26[4] = 13;
  lpm_1240708677632_prefix_26[5] = 0;
  lpm_1240708677632_prefix_26[6] = 0;
  lpm_1240708677632_prefix_26[7] = 0;
  lpm_1240708677632_prefix_26[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_26, 57, 1);
  // BDD node 61:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903338)[(w72 55834574865) -> (w72 55834574865)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_26(9);
  lpm_1240373133312_prefix_26[0] = 17;
  lpm_1240373133312_prefix_26[1] = 0;
  lpm_1240373133312_prefix_26[2] = 0;
  lpm_1240373133312_prefix_26[3] = 0;
  lpm_1240373133312_prefix_26[4] = 13;
  lpm_1240373133312_prefix_26[5] = 0;
  lpm_1240373133312_prefix_26[6] = 0;
  lpm_1240373133312_prefix_26[7] = 0;
  lpm_1240373133312_prefix_26[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_26, 57, 1);
  // BDD node 62:lpm_update(lpm:(w64 1240708677632), prefix:(w64 1243929903347)[(w72 60129542161) -> (w72 60129542161)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240708677632_prefix_27(9);
  lpm_1240708677632_prefix_27[0] = 17;
  lpm_1240708677632_prefix_27[1] = 0;
  lpm_1240708677632_prefix_27[2] = 0;
  lpm_1240708677632_prefix_27[3] = 0;
  lpm_1240708677632_prefix_27[4] = 14;
  lpm_1240708677632_prefix_27[5] = 0;
  lpm_1240708677632_prefix_27[6] = 0;
  lpm_1240708677632_prefix_27[7] = 0;
  lpm_1240708677632_prefix_27[8] = 0;
  state->lpm_1240708677632.update(lpm_1240708677632_prefix_27, 57, 1);
  // BDD node 63:lpm_update(lpm:(w64 1240373133312), prefix:(w64 1243929903347)[(w72 60129542161) -> (w72 60129542161)], prefixlen:(w32 57), value:(w32 1))
  // Module DataplaneLPMUpdate
  buffer_t lpm_1240373133312_prefix_27(9);
  lpm_1240373133312_prefix_27[0] = 17;
  lpm_1240373133312_prefix_27[1] = 0;
  lpm_1240373133312_prefix_27[2] = 0;
  lpm_1240373133312_prefix_27[3] = 0;
  lpm_1240373133312_prefix_27[4] = 14;
  lpm_1240373133312_prefix_27[5] = 0;
  lpm_1240373133312_prefix_27[6] = 0;
  lpm_1240373133312_prefix_27[7] = 0;
  lpm_1240373133312_prefix_27[8] = 0;
  state->lpm_1240373133312.update(lpm_1240373133312_prefix_27, 57, 1);

}

void sycon::nf_exit() {

}

void sycon::nf_args(CLI::App &app) {

}

void sycon::nf_user_signal_handler() {

}

struct cpu_hdr_extra_t {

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





  if (trigger_update_ipv4_tcpudp_checksums) {
    update_ipv4_tcpudp_checksums(l3_hdr, l4_hdr);
  }

  return result;
}

int main(int argc, char **argv) { SYNAPSE_CONTROLLER_MAIN(argc, argv) }
