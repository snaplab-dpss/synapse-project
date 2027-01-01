#include <sycon/sycon.h>
#include <sycon/libnf.h>

using namespace sycon;

struct state_t : public nf_state_t {
  IngressPortToNFDev ingress_port_to_nf_dev;
  ForwardingTbl forwarding_tbl;
  GuardedMapTable guarded_map_table_1249835474944;
  VectorRegister vector_register_1251982962688;
  DchainTable dchain_table_1241094553600;
  BloomFilter bf_1248761733120;
  VectorTable vector_table_1246614245376;
  VectorTable vector_table_1253056708608;

  state_t()
    : ingress_port_to_nf_dev(),
      forwarding_tbl(),
      guarded_map_table_1249835474944("guarded_map_table_1249835474944",{"Ingress.guarded_map_table_1249835474944_145",},"Ingress.guarded_map_table_1249835474944_guard", 1000LL),
      vector_register_1251982962688("vector_register_1251982962688",{"Ingress.vector_register_1251982962688_0",}),
      dchain_table_1241094553600("dchain_table_1241094553600",{"Ingress.dchain_table_1241094553600_167",}, 1000LL),
      bf_1248761733120("bf_1248761733120",{"Ingress.bf_1248761733120_row_0", "Ingress.bf_1248761733120_row_1", "Ingress.bf_1248761733120_row_2", "Ingress.bf_1248761733120_row_3", }, 10000LL),
      vector_table_1246614245376("vector_table_1246614245376",{"Ingress.vector_table_1246614245376_142",}),
      vector_table_1253056708608("vector_table_1253056708608",{"Ingress.vector_table_1253056708608_192","Ingress.vector_table_1253056708608_270",})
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
  // BDD node 0:map_allocate(capacity:(w32 65536), key_size:(w32 4), map_out:(w64 1242453508096)[(w64 0) -> (w64 1249835474944)])
  // Module DataplaneGuardedMapTableAllocate
  // BDD node 2:vector_allocate(elem_size:(w32 4), capacity:(w32 65536), vector_out:(w64 1242453508128)[(w64 0) -> (w64 1251982962688)])
  // Module DataplaneVectorRegisterAllocate
  // BDD node 3:dchain_allocate(index_range:(w32 65536), chain_out:(w64 1242453508112)[ -> (w64 1241094553600)])
  // Module DataplaneDchainTableAllocate
  // BDD node 4:bf_allocate(height:(w32 4), width:(w32 1024), key_size:(w16 6), cleanup_interval:(w64 10000000000), bf_out:(w64 1242453508120)[(w64 0) -> (w64 1248761733120)])
  // Module DataplaneBloomFilterAllocate
  // BDD node 5:vector_allocate(elem_size:(w32 4), capacity:(w32 32), vector_out:(w64 1242453508136)[(w64 0) -> (w64 1246614245376)])
  // Module DataplaneVectorTableAllocate
  // BDD node 6:vector_allocate(elem_size:(w32 2), capacity:(w32 32), vector_out:(w64 1242453508144)[(w64 0) -> (w64 1253056708608)])
  // Module DataplaneVectorTableAllocate
  // BDD node 7:vector_borrow(vector:(w64 1246614245376), index:(w32 0), val_out:(w64 1649988861952)[ -> (w64 1240152932352)])
  // Module Ignore
  // BDD node 8:vector_return(vector:(w64 1246614245376), index:(w32 0), value:(w64 1240152932352)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_0(4);
  vector_table_1246614245376_value_0.set(0, 4, 1);
  state->vector_table_1246614245376.write(0, vector_table_1246614245376_value_0);
  // BDD node 9:vector_borrow(vector:(w64 1253056708608), index:(w32 0), val_out:(w64 1649812701184)[ -> (w64 1239884496896)])
  // Module Ignore
  // BDD node 10:vector_return(vector:(w64 1253056708608), index:(w32 0), value:(w64 1239884496896)[(w16 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_0(2);
  vector_table_1253056708608_value_0.set(0, 2, 1);
  state->vector_table_1253056708608.write(0, vector_table_1253056708608_value_0);
  // BDD node 11:vector_borrow(vector:(w64 1246614245376), index:(w32 1), val_out:(w64 1649988861952)[ -> (w64 1239121133568)])
  // Module Ignore
  // BDD node 12:vector_return(vector:(w64 1246614245376), index:(w32 1), value:(w64 1239121133568)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_1(4);
  vector_table_1246614245376_value_1.set(0, 4, 0);
  state->vector_table_1246614245376.write(1, vector_table_1246614245376_value_1);
  // BDD node 13:vector_borrow(vector:(w64 1253056708608), index:(w32 1), val_out:(w64 1649812701184)[ -> (w64 1239389569024)])
  // Module Ignore
  // BDD node 14:vector_return(vector:(w64 1253056708608), index:(w32 1), value:(w64 1239389569024)[(w16 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_1(2);
  vector_table_1253056708608_value_1.set(0, 2, 0);
  state->vector_table_1253056708608.write(1, vector_table_1253056708608_value_1);
  // BDD node 15:vector_borrow(vector:(w64 1246614245376), index:(w32 2), val_out:(w64 1649988861952)[ -> (w64 1240148738048)])
  // Module Ignore
  // BDD node 16:vector_return(vector:(w64 1246614245376), index:(w32 2), value:(w64 1240148738048)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_2(4);
  vector_table_1246614245376_value_2.set(0, 4, 1);
  state->vector_table_1246614245376.write(2, vector_table_1246614245376_value_2);
  // BDD node 17:vector_borrow(vector:(w64 1253056708608), index:(w32 2), val_out:(w64 1649812701184)[ -> (w64 1239880302592)])
  // Module Ignore
  // BDD node 18:vector_return(vector:(w64 1253056708608), index:(w32 2), value:(w64 1239880302592)[(w16 3)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_2(2);
  vector_table_1253056708608_value_2.set(0, 2, 3);
  state->vector_table_1253056708608.write(2, vector_table_1253056708608_value_2);
  // BDD node 19:vector_borrow(vector:(w64 1246614245376), index:(w32 3), val_out:(w64 1649988861952)[ -> (w64 1239125327872)])
  // Module Ignore
  // BDD node 20:vector_return(vector:(w64 1246614245376), index:(w32 3), value:(w64 1239125327872)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_3(4);
  vector_table_1246614245376_value_3.set(0, 4, 0);
  state->vector_table_1246614245376.write(3, vector_table_1246614245376_value_3);
  // BDD node 21:vector_borrow(vector:(w64 1253056708608), index:(w32 3), val_out:(w64 1649812701184)[ -> (w64 1239393763328)])
  // Module Ignore
  // BDD node 22:vector_return(vector:(w64 1253056708608), index:(w32 3), value:(w64 1239393763328)[(w16 2)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_3(2);
  vector_table_1253056708608_value_3.set(0, 2, 2);
  state->vector_table_1253056708608.write(3, vector_table_1253056708608_value_3);
  // BDD node 23:vector_borrow(vector:(w64 1246614245376), index:(w32 4), val_out:(w64 1649988861952)[ -> (w64 1240144543744)])
  // Module Ignore
  // BDD node 24:vector_return(vector:(w64 1246614245376), index:(w32 4), value:(w64 1240144543744)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_4(4);
  vector_table_1246614245376_value_4.set(0, 4, 1);
  state->vector_table_1246614245376.write(4, vector_table_1246614245376_value_4);
  // BDD node 25:vector_borrow(vector:(w64 1253056708608), index:(w32 4), val_out:(w64 1649812701184)[ -> (w64 1239876108288)])
  // Module Ignore
  // BDD node 26:vector_return(vector:(w64 1253056708608), index:(w32 4), value:(w64 1239876108288)[(w16 5)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_4(2);
  vector_table_1253056708608_value_4.set(0, 2, 5);
  state->vector_table_1253056708608.write(4, vector_table_1253056708608_value_4);
  // BDD node 27:vector_borrow(vector:(w64 1246614245376), index:(w32 5), val_out:(w64 1649988861952)[ -> (w64 1239129522176)])
  // Module Ignore
  // BDD node 28:vector_return(vector:(w64 1246614245376), index:(w32 5), value:(w64 1239129522176)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_5(4);
  vector_table_1246614245376_value_5.set(0, 4, 0);
  state->vector_table_1246614245376.write(5, vector_table_1246614245376_value_5);
  // BDD node 29:vector_borrow(vector:(w64 1253056708608), index:(w32 5), val_out:(w64 1649812701184)[ -> (w64 1239397957632)])
  // Module Ignore
  // BDD node 30:vector_return(vector:(w64 1253056708608), index:(w32 5), value:(w64 1239397957632)[(w16 4)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_5(2);
  vector_table_1253056708608_value_5.set(0, 2, 4);
  state->vector_table_1253056708608.write(5, vector_table_1253056708608_value_5);
  // BDD node 31:vector_borrow(vector:(w64 1246614245376), index:(w32 6), val_out:(w64 1649988861952)[ -> (w64 1240140349440)])
  // Module Ignore
  // BDD node 32:vector_return(vector:(w64 1246614245376), index:(w32 6), value:(w64 1240140349440)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_6(4);
  vector_table_1246614245376_value_6.set(0, 4, 1);
  state->vector_table_1246614245376.write(6, vector_table_1246614245376_value_6);
  // BDD node 33:vector_borrow(vector:(w64 1253056708608), index:(w32 6), val_out:(w64 1649812701184)[ -> (w64 1239871913984)])
  // Module Ignore
  // BDD node 34:vector_return(vector:(w64 1253056708608), index:(w32 6), value:(w64 1239871913984)[(w16 7)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_6(2);
  vector_table_1253056708608_value_6.set(0, 2, 7);
  state->vector_table_1253056708608.write(6, vector_table_1253056708608_value_6);
  // BDD node 35:vector_borrow(vector:(w64 1246614245376), index:(w32 7), val_out:(w64 1649988861952)[ -> (w64 1239133716480)])
  // Module Ignore
  // BDD node 36:vector_return(vector:(w64 1246614245376), index:(w32 7), value:(w64 1239133716480)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_7(4);
  vector_table_1246614245376_value_7.set(0, 4, 0);
  state->vector_table_1246614245376.write(7, vector_table_1246614245376_value_7);
  // BDD node 37:vector_borrow(vector:(w64 1253056708608), index:(w32 7), val_out:(w64 1649812701184)[ -> (w64 1239402151936)])
  // Module Ignore
  // BDD node 38:vector_return(vector:(w64 1253056708608), index:(w32 7), value:(w64 1239402151936)[(w16 6)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_7(2);
  vector_table_1253056708608_value_7.set(0, 2, 6);
  state->vector_table_1253056708608.write(7, vector_table_1253056708608_value_7);
  // BDD node 39:vector_borrow(vector:(w64 1246614245376), index:(w32 8), val_out:(w64 1649988861952)[ -> (w64 1240136155136)])
  // Module Ignore
  // BDD node 40:vector_return(vector:(w64 1246614245376), index:(w32 8), value:(w64 1240136155136)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_8(4);
  vector_table_1246614245376_value_8.set(0, 4, 1);
  state->vector_table_1246614245376.write(8, vector_table_1246614245376_value_8);
  // BDD node 41:vector_borrow(vector:(w64 1253056708608), index:(w32 8), val_out:(w64 1649812701184)[ -> (w64 1239867719680)])
  // Module Ignore
  // BDD node 42:vector_return(vector:(w64 1253056708608), index:(w32 8), value:(w64 1239867719680)[(w16 9)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_8(2);
  vector_table_1253056708608_value_8.set(0, 2, 9);
  state->vector_table_1253056708608.write(8, vector_table_1253056708608_value_8);
  // BDD node 43:vector_borrow(vector:(w64 1246614245376), index:(w32 9), val_out:(w64 1649988861952)[ -> (w64 1239137910784)])
  // Module Ignore
  // BDD node 44:vector_return(vector:(w64 1246614245376), index:(w32 9), value:(w64 1239137910784)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_9(4);
  vector_table_1246614245376_value_9.set(0, 4, 0);
  state->vector_table_1246614245376.write(9, vector_table_1246614245376_value_9);
  // BDD node 45:vector_borrow(vector:(w64 1253056708608), index:(w32 9), val_out:(w64 1649812701184)[ -> (w64 1239406346240)])
  // Module Ignore
  // BDD node 46:vector_return(vector:(w64 1253056708608), index:(w32 9), value:(w64 1239406346240)[(w16 8)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_9(2);
  vector_table_1253056708608_value_9.set(0, 2, 8);
  state->vector_table_1253056708608.write(9, vector_table_1253056708608_value_9);
  // BDD node 47:vector_borrow(vector:(w64 1246614245376), index:(w32 10), val_out:(w64 1649988861952)[ -> (w64 1240131960832)])
  // Module Ignore
  // BDD node 48:vector_return(vector:(w64 1246614245376), index:(w32 10), value:(w64 1240131960832)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_10(4);
  vector_table_1246614245376_value_10.set(0, 4, 1);
  state->vector_table_1246614245376.write(10, vector_table_1246614245376_value_10);
  // BDD node 49:vector_borrow(vector:(w64 1253056708608), index:(w32 10), val_out:(w64 1649812701184)[ -> (w64 1239863525376)])
  // Module Ignore
  // BDD node 50:vector_return(vector:(w64 1253056708608), index:(w32 10), value:(w64 1239863525376)[(w16 11)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_10(2);
  vector_table_1253056708608_value_10.set(0, 2, 11);
  state->vector_table_1253056708608.write(10, vector_table_1253056708608_value_10);
  // BDD node 51:vector_borrow(vector:(w64 1246614245376), index:(w32 11), val_out:(w64 1649988861952)[ -> (w64 1239142105088)])
  // Module Ignore
  // BDD node 52:vector_return(vector:(w64 1246614245376), index:(w32 11), value:(w64 1239142105088)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_11(4);
  vector_table_1246614245376_value_11.set(0, 4, 0);
  state->vector_table_1246614245376.write(11, vector_table_1246614245376_value_11);
  // BDD node 53:vector_borrow(vector:(w64 1253056708608), index:(w32 11), val_out:(w64 1649812701184)[ -> (w64 1239410540544)])
  // Module Ignore
  // BDD node 54:vector_return(vector:(w64 1253056708608), index:(w32 11), value:(w64 1239410540544)[(w16 10)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_11(2);
  vector_table_1253056708608_value_11.set(0, 2, 10);
  state->vector_table_1253056708608.write(11, vector_table_1253056708608_value_11);
  // BDD node 55:vector_borrow(vector:(w64 1246614245376), index:(w32 12), val_out:(w64 1649988861952)[ -> (w64 1240127766528)])
  // Module Ignore
  // BDD node 56:vector_return(vector:(w64 1246614245376), index:(w32 12), value:(w64 1240127766528)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_12(4);
  vector_table_1246614245376_value_12.set(0, 4, 1);
  state->vector_table_1246614245376.write(12, vector_table_1246614245376_value_12);
  // BDD node 57:vector_borrow(vector:(w64 1253056708608), index:(w32 12), val_out:(w64 1649812701184)[ -> (w64 1239859331072)])
  // Module Ignore
  // BDD node 58:vector_return(vector:(w64 1253056708608), index:(w32 12), value:(w64 1239859331072)[(w16 13)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_12(2);
  vector_table_1253056708608_value_12.set(0, 2, 13);
  state->vector_table_1253056708608.write(12, vector_table_1253056708608_value_12);
  // BDD node 59:vector_borrow(vector:(w64 1246614245376), index:(w32 13), val_out:(w64 1649988861952)[ -> (w64 1239146299392)])
  // Module Ignore
  // BDD node 60:vector_return(vector:(w64 1246614245376), index:(w32 13), value:(w64 1239146299392)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_13(4);
  vector_table_1246614245376_value_13.set(0, 4, 0);
  state->vector_table_1246614245376.write(13, vector_table_1246614245376_value_13);
  // BDD node 61:vector_borrow(vector:(w64 1253056708608), index:(w32 13), val_out:(w64 1649812701184)[ -> (w64 1239414734848)])
  // Module Ignore
  // BDD node 62:vector_return(vector:(w64 1253056708608), index:(w32 13), value:(w64 1239414734848)[(w16 12)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_13(2);
  vector_table_1253056708608_value_13.set(0, 2, 12);
  state->vector_table_1253056708608.write(13, vector_table_1253056708608_value_13);
  // BDD node 63:vector_borrow(vector:(w64 1246614245376), index:(w32 14), val_out:(w64 1649988861952)[ -> (w64 1240123572224)])
  // Module Ignore
  // BDD node 64:vector_return(vector:(w64 1246614245376), index:(w32 14), value:(w64 1240123572224)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_14(4);
  vector_table_1246614245376_value_14.set(0, 4, 1);
  state->vector_table_1246614245376.write(14, vector_table_1246614245376_value_14);
  // BDD node 65:vector_borrow(vector:(w64 1253056708608), index:(w32 14), val_out:(w64 1649812701184)[ -> (w64 1239855136768)])
  // Module Ignore
  // BDD node 66:vector_return(vector:(w64 1253056708608), index:(w32 14), value:(w64 1239855136768)[(w16 15)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_14(2);
  vector_table_1253056708608_value_14.set(0, 2, 15);
  state->vector_table_1253056708608.write(14, vector_table_1253056708608_value_14);
  // BDD node 67:vector_borrow(vector:(w64 1246614245376), index:(w32 15), val_out:(w64 1649988861952)[ -> (w64 1239150493696)])
  // Module Ignore
  // BDD node 68:vector_return(vector:(w64 1246614245376), index:(w32 15), value:(w64 1239150493696)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_15(4);
  vector_table_1246614245376_value_15.set(0, 4, 0);
  state->vector_table_1246614245376.write(15, vector_table_1246614245376_value_15);
  // BDD node 69:vector_borrow(vector:(w64 1253056708608), index:(w32 15), val_out:(w64 1649812701184)[ -> (w64 1239418929152)])
  // Module Ignore
  // BDD node 70:vector_return(vector:(w64 1253056708608), index:(w32 15), value:(w64 1239418929152)[(w16 14)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_15(2);
  vector_table_1253056708608_value_15.set(0, 2, 14);
  state->vector_table_1253056708608.write(15, vector_table_1253056708608_value_15);
  // BDD node 71:vector_borrow(vector:(w64 1246614245376), index:(w32 16), val_out:(w64 1649988861952)[ -> (w64 1240119377920)])
  // Module Ignore
  // BDD node 72:vector_return(vector:(w64 1246614245376), index:(w32 16), value:(w64 1240119377920)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_16(4);
  vector_table_1246614245376_value_16.set(0, 4, 1);
  state->vector_table_1246614245376.write(16, vector_table_1246614245376_value_16);
  // BDD node 73:vector_borrow(vector:(w64 1253056708608), index:(w32 16), val_out:(w64 1649812701184)[ -> (w64 1239850942464)])
  // Module Ignore
  // BDD node 74:vector_return(vector:(w64 1253056708608), index:(w32 16), value:(w64 1239850942464)[(w16 17)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_16(2);
  vector_table_1253056708608_value_16.set(0, 2, 17);
  state->vector_table_1253056708608.write(16, vector_table_1253056708608_value_16);
  // BDD node 75:vector_borrow(vector:(w64 1246614245376), index:(w32 17), val_out:(w64 1649988861952)[ -> (w64 1239154688000)])
  // Module Ignore
  // BDD node 76:vector_return(vector:(w64 1246614245376), index:(w32 17), value:(w64 1239154688000)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_17(4);
  vector_table_1246614245376_value_17.set(0, 4, 0);
  state->vector_table_1246614245376.write(17, vector_table_1246614245376_value_17);
  // BDD node 77:vector_borrow(vector:(w64 1253056708608), index:(w32 17), val_out:(w64 1649812701184)[ -> (w64 1239423123456)])
  // Module Ignore
  // BDD node 78:vector_return(vector:(w64 1253056708608), index:(w32 17), value:(w64 1239423123456)[(w16 16)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_17(2);
  vector_table_1253056708608_value_17.set(0, 2, 16);
  state->vector_table_1253056708608.write(17, vector_table_1253056708608_value_17);
  // BDD node 79:vector_borrow(vector:(w64 1246614245376), index:(w32 18), val_out:(w64 1649988861952)[ -> (w64 1240115183616)])
  // Module Ignore
  // BDD node 80:vector_return(vector:(w64 1246614245376), index:(w32 18), value:(w64 1240115183616)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_18(4);
  vector_table_1246614245376_value_18.set(0, 4, 1);
  state->vector_table_1246614245376.write(18, vector_table_1246614245376_value_18);
  // BDD node 81:vector_borrow(vector:(w64 1253056708608), index:(w32 18), val_out:(w64 1649812701184)[ -> (w64 1239846748160)])
  // Module Ignore
  // BDD node 82:vector_return(vector:(w64 1253056708608), index:(w32 18), value:(w64 1239846748160)[(w16 19)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_18(2);
  vector_table_1253056708608_value_18.set(0, 2, 19);
  state->vector_table_1253056708608.write(18, vector_table_1253056708608_value_18);
  // BDD node 83:vector_borrow(vector:(w64 1246614245376), index:(w32 19), val_out:(w64 1649988861952)[ -> (w64 1239158882304)])
  // Module Ignore
  // BDD node 84:vector_return(vector:(w64 1246614245376), index:(w32 19), value:(w64 1239158882304)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_19(4);
  vector_table_1246614245376_value_19.set(0, 4, 0);
  state->vector_table_1246614245376.write(19, vector_table_1246614245376_value_19);
  // BDD node 85:vector_borrow(vector:(w64 1253056708608), index:(w32 19), val_out:(w64 1649812701184)[ -> (w64 1239427317760)])
  // Module Ignore
  // BDD node 86:vector_return(vector:(w64 1253056708608), index:(w32 19), value:(w64 1239427317760)[(w16 18)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_19(2);
  vector_table_1253056708608_value_19.set(0, 2, 18);
  state->vector_table_1253056708608.write(19, vector_table_1253056708608_value_19);
  // BDD node 87:vector_borrow(vector:(w64 1246614245376), index:(w32 20), val_out:(w64 1649988861952)[ -> (w64 1240110989312)])
  // Module Ignore
  // BDD node 88:vector_return(vector:(w64 1246614245376), index:(w32 20), value:(w64 1240110989312)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_20(4);
  vector_table_1246614245376_value_20.set(0, 4, 1);
  state->vector_table_1246614245376.write(20, vector_table_1246614245376_value_20);
  // BDD node 89:vector_borrow(vector:(w64 1253056708608), index:(w32 20), val_out:(w64 1649812701184)[ -> (w64 1239842553856)])
  // Module Ignore
  // BDD node 90:vector_return(vector:(w64 1253056708608), index:(w32 20), value:(w64 1239842553856)[(w16 21)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_20(2);
  vector_table_1253056708608_value_20.set(0, 2, 21);
  state->vector_table_1253056708608.write(20, vector_table_1253056708608_value_20);
  // BDD node 91:vector_borrow(vector:(w64 1246614245376), index:(w32 21), val_out:(w64 1649988861952)[ -> (w64 1239163076608)])
  // Module Ignore
  // BDD node 92:vector_return(vector:(w64 1246614245376), index:(w32 21), value:(w64 1239163076608)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_21(4);
  vector_table_1246614245376_value_21.set(0, 4, 0);
  state->vector_table_1246614245376.write(21, vector_table_1246614245376_value_21);
  // BDD node 93:vector_borrow(vector:(w64 1253056708608), index:(w32 21), val_out:(w64 1649812701184)[ -> (w64 1239431512064)])
  // Module Ignore
  // BDD node 94:vector_return(vector:(w64 1253056708608), index:(w32 21), value:(w64 1239431512064)[(w16 20)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_21(2);
  vector_table_1253056708608_value_21.set(0, 2, 20);
  state->vector_table_1253056708608.write(21, vector_table_1253056708608_value_21);
  // BDD node 95:vector_borrow(vector:(w64 1246614245376), index:(w32 22), val_out:(w64 1649988861952)[ -> (w64 1240106795008)])
  // Module Ignore
  // BDD node 96:vector_return(vector:(w64 1246614245376), index:(w32 22), value:(w64 1240106795008)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_22(4);
  vector_table_1246614245376_value_22.set(0, 4, 1);
  state->vector_table_1246614245376.write(22, vector_table_1246614245376_value_22);
  // BDD node 97:vector_borrow(vector:(w64 1253056708608), index:(w32 22), val_out:(w64 1649812701184)[ -> (w64 1239838359552)])
  // Module Ignore
  // BDD node 98:vector_return(vector:(w64 1253056708608), index:(w32 22), value:(w64 1239838359552)[(w16 23)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_22(2);
  vector_table_1253056708608_value_22.set(0, 2, 23);
  state->vector_table_1253056708608.write(22, vector_table_1253056708608_value_22);
  // BDD node 99:vector_borrow(vector:(w64 1246614245376), index:(w32 23), val_out:(w64 1649988861952)[ -> (w64 1239167270912)])
  // Module Ignore
  // BDD node 100:vector_return(vector:(w64 1246614245376), index:(w32 23), value:(w64 1239167270912)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_23(4);
  vector_table_1246614245376_value_23.set(0, 4, 0);
  state->vector_table_1246614245376.write(23, vector_table_1246614245376_value_23);
  // BDD node 101:vector_borrow(vector:(w64 1253056708608), index:(w32 23), val_out:(w64 1649812701184)[ -> (w64 1239435706368)])
  // Module Ignore
  // BDD node 102:vector_return(vector:(w64 1253056708608), index:(w32 23), value:(w64 1239435706368)[(w16 22)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_23(2);
  vector_table_1253056708608_value_23.set(0, 2, 22);
  state->vector_table_1253056708608.write(23, vector_table_1253056708608_value_23);
  // BDD node 103:vector_borrow(vector:(w64 1246614245376), index:(w32 24), val_out:(w64 1649988861952)[ -> (w64 1240102600704)])
  // Module Ignore
  // BDD node 104:vector_return(vector:(w64 1246614245376), index:(w32 24), value:(w64 1240102600704)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_24(4);
  vector_table_1246614245376_value_24.set(0, 4, 1);
  state->vector_table_1246614245376.write(24, vector_table_1246614245376_value_24);
  // BDD node 105:vector_borrow(vector:(w64 1253056708608), index:(w32 24), val_out:(w64 1649812701184)[ -> (w64 1239834165248)])
  // Module Ignore
  // BDD node 106:vector_return(vector:(w64 1253056708608), index:(w32 24), value:(w64 1239834165248)[(w16 25)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_24(2);
  vector_table_1253056708608_value_24.set(0, 2, 25);
  state->vector_table_1253056708608.write(24, vector_table_1253056708608_value_24);
  // BDD node 107:vector_borrow(vector:(w64 1246614245376), index:(w32 25), val_out:(w64 1649988861952)[ -> (w64 1239171465216)])
  // Module Ignore
  // BDD node 108:vector_return(vector:(w64 1246614245376), index:(w32 25), value:(w64 1239171465216)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_25(4);
  vector_table_1246614245376_value_25.set(0, 4, 0);
  state->vector_table_1246614245376.write(25, vector_table_1246614245376_value_25);
  // BDD node 109:vector_borrow(vector:(w64 1253056708608), index:(w32 25), val_out:(w64 1649812701184)[ -> (w64 1239439900672)])
  // Module Ignore
  // BDD node 110:vector_return(vector:(w64 1253056708608), index:(w32 25), value:(w64 1239439900672)[(w16 24)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_25(2);
  vector_table_1253056708608_value_25.set(0, 2, 24);
  state->vector_table_1253056708608.write(25, vector_table_1253056708608_value_25);
  // BDD node 111:vector_borrow(vector:(w64 1246614245376), index:(w32 26), val_out:(w64 1649988861952)[ -> (w64 1240098406400)])
  // Module Ignore
  // BDD node 112:vector_return(vector:(w64 1246614245376), index:(w32 26), value:(w64 1240098406400)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_26(4);
  vector_table_1246614245376_value_26.set(0, 4, 1);
  state->vector_table_1246614245376.write(26, vector_table_1246614245376_value_26);
  // BDD node 113:vector_borrow(vector:(w64 1253056708608), index:(w32 26), val_out:(w64 1649812701184)[ -> (w64 1239829970944)])
  // Module Ignore
  // BDD node 114:vector_return(vector:(w64 1253056708608), index:(w32 26), value:(w64 1239829970944)[(w16 27)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_26(2);
  vector_table_1253056708608_value_26.set(0, 2, 27);
  state->vector_table_1253056708608.write(26, vector_table_1253056708608_value_26);
  // BDD node 115:vector_borrow(vector:(w64 1246614245376), index:(w32 27), val_out:(w64 1649988861952)[ -> (w64 1239175659520)])
  // Module Ignore
  // BDD node 116:vector_return(vector:(w64 1246614245376), index:(w32 27), value:(w64 1239175659520)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_27(4);
  vector_table_1246614245376_value_27.set(0, 4, 0);
  state->vector_table_1246614245376.write(27, vector_table_1246614245376_value_27);
  // BDD node 117:vector_borrow(vector:(w64 1253056708608), index:(w32 27), val_out:(w64 1649812701184)[ -> (w64 1239444094976)])
  // Module Ignore
  // BDD node 118:vector_return(vector:(w64 1253056708608), index:(w32 27), value:(w64 1239444094976)[(w16 26)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_27(2);
  vector_table_1253056708608_value_27.set(0, 2, 26);
  state->vector_table_1253056708608.write(27, vector_table_1253056708608_value_27);
  // BDD node 119:vector_borrow(vector:(w64 1246614245376), index:(w32 28), val_out:(w64 1649988861952)[ -> (w64 1240094212096)])
  // Module Ignore
  // BDD node 120:vector_return(vector:(w64 1246614245376), index:(w32 28), value:(w64 1240094212096)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_28(4);
  vector_table_1246614245376_value_28.set(0, 4, 1);
  state->vector_table_1246614245376.write(28, vector_table_1246614245376_value_28);
  // BDD node 121:vector_borrow(vector:(w64 1253056708608), index:(w32 28), val_out:(w64 1649812701184)[ -> (w64 1239825776640)])
  // Module Ignore
  // BDD node 122:vector_return(vector:(w64 1253056708608), index:(w32 28), value:(w64 1239825776640)[(w16 29)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_28(2);
  vector_table_1253056708608_value_28.set(0, 2, 29);
  state->vector_table_1253056708608.write(28, vector_table_1253056708608_value_28);
  // BDD node 123:vector_borrow(vector:(w64 1246614245376), index:(w32 29), val_out:(w64 1649988861952)[ -> (w64 1239179853824)])
  // Module Ignore
  // BDD node 124:vector_return(vector:(w64 1246614245376), index:(w32 29), value:(w64 1239179853824)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_29(4);
  vector_table_1246614245376_value_29.set(0, 4, 0);
  state->vector_table_1246614245376.write(29, vector_table_1246614245376_value_29);
  // BDD node 125:vector_borrow(vector:(w64 1253056708608), index:(w32 29), val_out:(w64 1649812701184)[ -> (w64 1239448289280)])
  // Module Ignore
  // BDD node 126:vector_return(vector:(w64 1253056708608), index:(w32 29), value:(w64 1239448289280)[(w16 28)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_29(2);
  vector_table_1253056708608_value_29.set(0, 2, 28);
  state->vector_table_1253056708608.write(29, vector_table_1253056708608_value_29);
  // BDD node 127:vector_borrow(vector:(w64 1246614245376), index:(w32 30), val_out:(w64 1649988861952)[ -> (w64 1240090017792)])
  // Module Ignore
  // BDD node 128:vector_return(vector:(w64 1246614245376), index:(w32 30), value:(w64 1240090017792)[(w32 1)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_30(4);
  vector_table_1246614245376_value_30.set(0, 4, 1);
  state->vector_table_1246614245376.write(30, vector_table_1246614245376_value_30);
  // BDD node 129:vector_borrow(vector:(w64 1253056708608), index:(w32 30), val_out:(w64 1649812701184)[ -> (w64 1239821582336)])
  // Module Ignore
  // BDD node 130:vector_return(vector:(w64 1253056708608), index:(w32 30), value:(w64 1239821582336)[(w16 31)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_30(2);
  vector_table_1253056708608_value_30.set(0, 2, 31);
  state->vector_table_1253056708608.write(30, vector_table_1253056708608_value_30);
  // BDD node 131:vector_borrow(vector:(w64 1246614245376), index:(w32 31), val_out:(w64 1649988861952)[ -> (w64 1239184048128)])
  // Module Ignore
  // BDD node 132:vector_return(vector:(w64 1246614245376), index:(w32 31), value:(w64 1239184048128)[(w32 0)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1246614245376_value_31(4);
  vector_table_1246614245376_value_31.set(0, 4, 0);
  state->vector_table_1246614245376.write(31, vector_table_1246614245376_value_31);
  // BDD node 133:vector_borrow(vector:(w64 1253056708608), index:(w32 31), val_out:(w64 1649812701184)[ -> (w64 1239452483584)])
  // Module Ignore
  // BDD node 134:vector_return(vector:(w64 1253056708608), index:(w32 31), value:(w64 1239452483584)[(w16 30)])
  // Module DataplaneVectorTableUpdate
  buffer_t vector_table_1253056708608_value_31(2);
  vector_table_1253056708608_value_31.set(0, 2, 30);
  state->vector_table_1253056708608.write(31, vector_table_1253056708608_value_31);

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
  u32 bf_query_estimate__169;
  u32 vector_data__168;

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
    // EP node  6371
    // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_0 = packet_consume(pkt, 14);
    // EP node  6372
    // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_1 = packet_consume(pkt, 20);
    // EP node  6373
    // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
    u8* hdr_2 = packet_consume(pkt, 4);
    // EP node  6374
    // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
    buffer_t value_0;
    state->vector_table_1246614245376.read((u16)(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull), value_0);
    // EP node  6375
    // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
    if ((0) == ((u32)value_0.get(0, 4))) {
      // EP node  6376
      // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
      // EP node  6379
      // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
      buffer_t guarded_map_table_1249835474944_key_0(4);
      guarded_map_table_1249835474944_key_0[0] = *(u8*)(hdr_1 + 12);
      guarded_map_table_1249835474944_key_0[1] = *(u8*)(hdr_1 + 13);
      guarded_map_table_1249835474944_key_0[2] = *(u8*)(hdr_1 + 14);
      guarded_map_table_1249835474944_key_0[3] = *(u8*)(hdr_1 + 15);
      u32 value_1;
      bool found_0 = state->guarded_map_table_1249835474944.get(guarded_map_table_1249835474944_key_0, value_1);
      // EP node  6380
      // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
      if ((0) == (found_0)) {
        // EP node  6381
        // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
        // EP node  9315
        // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
        u32 allocated_index_0;
        bool success_0 = state->dchain_table_1241094553600.allocate_new_index(allocated_index_0);
        // EP node  9388
        // BDD node 148:if ((Eq (w32 0) (ReadLSB w32 (w32 0) not_out_of_space__147))
        if ((0) == (success_0)) {
          // EP node  9389
          // BDD node 148:if ((Eq (w32 0) (ReadLSB w32 (w32 0) not_out_of_space__147))
          // EP node  10973
          // BDD node 149:vector_borrow(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), val_out:(w64 1650005639168)[ -> (w64 1239884496896)])
          buffer_t value_2;
          state->vector_table_1253056708608.read((u16)(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull), value_2);
          // EP node  11324
          // BDD node 150:vector_return(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), value:(w64 1239884496896)[(ReadLSB w16 (w32 0) vector_data__149)])
          // EP node  12517
          // BDD node 154:FORWARD
          cpu_hdr->egress_dev = bswap16((u16)value_2.get(0, 2));
        } else {
          // EP node  9390
          // BDD node 148:if ((Eq (w32 0) (ReadLSB w32 (w32 0) not_out_of_space__147))
          // EP node  9692
          // BDD node 156:map_put(map:(w64 1249835474944), key:(w64 1239903371264)[(ReadLSB w32 (w32 268) packet_chunks) -> (ReadLSB w32 (w32 268) packet_chunks)], value:(ReadLSB w32 (w32 0) new_index__147))
          buffer_t guarded_map_table_1249835474944_key_1(4);
          guarded_map_table_1249835474944_key_1[0] = *(u8*)(hdr_1 + 12);
          guarded_map_table_1249835474944_key_1[1] = *(u8*)(hdr_1 + 13);
          guarded_map_table_1249835474944_key_1[2] = *(u8*)(hdr_1 + 14);
          guarded_map_table_1249835474944_key_1[3] = *(u8*)(hdr_1 + 15);
          state->guarded_map_table_1249835474944.put(guarded_map_table_1249835474944_key_1, allocated_index_0);
          // EP node  9923
          // BDD node 158:vector_borrow(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) new_index__147), val_out:(w64 1650030804992)[ -> (w64 1240134057984)])
          // EP node  10235
          // BDD node 159:vector_return(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) new_index__147), value:(w64 1240134057984)[(w32 1)])
          buffer_t vector_register_1251982962688_value_0(4);
          vector_register_1251982962688_value_0.set(0, 4, 1);
          state->vector_register_1251982962688.put(allocated_index_0, vector_register_1251982962688_value_0);
          // EP node  10315
          // BDD node 160:bf_set(bf:(w64 1248761733120), key:(w64 1649997250560)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
          buffer_t bf_1248761733120_key_0(6);
          bf_1248761733120_key_0[0] = *(u8*)(hdr_1 + 12);
          bf_1248761733120_key_0[1] = *(u8*)(hdr_1 + 13);
          bf_1248761733120_key_0[2] = *(u8*)(hdr_1 + 14);
          bf_1248761733120_key_0[3] = *(u8*)(hdr_1 + 15);
          bf_1248761733120_key_0[4] = *(u8*)(hdr_2 + 2);
          bf_1248761733120_key_0[5] = *(u8*)(hdr_2 + 3);
          state->bf_1248761733120.set(bf_1248761733120_key_0);
          // EP node  10395
          // BDD node 161:vector_borrow(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), val_out:(w64 1650005639168)[ -> (w64 1239884496896)])
          buffer_t value_3;
          state->vector_table_1253056708608.read((u16)(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull), value_3);
          // EP node  10476
          // BDD node 162:vector_return(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), value:(w64 1239884496896)[(ReadLSB w16 (w32 0) vector_data__161)])
          // EP node  10886
          // BDD node 166:FORWARD
          cpu_hdr->egress_dev = bswap16((u16)value_3.get(0, 2));
        }
      } else {
        // EP node  6382
        // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
        // EP node  6383
        // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
        result.abort_transaction = true;
        cpu_hdr->trigger_dataplane_execution = 1;
        return result;
      }
    } else {
      // EP node  6377
      // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
      // EP node  6378
      // BDD node 147:dchain_allocate_new_index(chain:(w64 1241094553600), index_out:(w64 1649745592320)[(w32 4294967295) -> (ReadLSB w32 (w32 0) new_index__147)], time:(ReadLSB w64 (w32 0) next_time))
      result.abort_transaction = true;
      cpu_hdr->trigger_dataplane_execution = 1;
      return result;
    }
  }
  else if (bswap16(cpu_hdr->code_path) == 0) {
    // EP node  6123
    // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
    u8* hdr_3 = packet_consume(pkt, 14);
    // EP node  6124
    // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
    u8* hdr_4 = packet_consume(pkt, 20);
    // EP node  6125
    // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
    u8* hdr_5 = packet_consume(pkt, 4);
    // EP node  6126
    // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
    buffer_t value_4;
    state->vector_table_1246614245376.read((u16)(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull), value_4);
    // EP node  6127
    // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
    if ((0) == ((u32)value_4.get(0, 4))) {
      // EP node  6128
      // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
      // EP node  6131
      // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
      buffer_t guarded_map_table_1249835474944_key_2(4);
      guarded_map_table_1249835474944_key_2[0] = *(u8*)(hdr_4 + 12);
      guarded_map_table_1249835474944_key_2[1] = *(u8*)(hdr_4 + 13);
      guarded_map_table_1249835474944_key_2[2] = *(u8*)(hdr_4 + 14);
      guarded_map_table_1249835474944_key_2[3] = *(u8*)(hdr_4 + 15);
      u32 value_5;
      bool found_1 = state->guarded_map_table_1249835474944.get(guarded_map_table_1249835474944_key_2, value_5);
      // EP node  6132
      // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
      if ((0) == (found_1)) {
        // EP node  6133
        // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
        // EP node  6135
        // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
        result.abort_transaction = true;
        cpu_hdr->trigger_dataplane_execution = 1;
        return result;
      } else {
        // EP node  6134
        // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
        // EP node  6136
        // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
        buffer_t vector_register_1251982962688_cell_0;
        state->vector_register_1251982962688.get(value_5, vector_register_1251982962688_cell_0);
        u32 value_6 = vector_register_1251982962688_cell_0.get(0, 4);
        // EP node  8619
        // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
        buffer_t bf_1248761733120_key_1(6);
        bf_1248761733120_key_1[0] = *(u8*)(hdr_4 + 12);
        bf_1248761733120_key_1[1] = *(u8*)(hdr_4 + 13);
        bf_1248761733120_key_1[2] = *(u8*)(hdr_4 + 14);
        bf_1248761733120_key_1[3] = *(u8*)(hdr_4 + 15);
        bf_1248761733120_key_1[4] = *(u8*)(hdr_5 + 2);
        bf_1248761733120_key_1[5] = *(u8*)(hdr_5 + 3);
        state->bf_1248761733120.set(bf_1248761733120_key_1);
        // EP node  8684
        // BDD node 171:if ((Eq (w32 0) (ReadLSB w32 (w32 0) bf_query_estimate__169))
        if ((0) == (bswap32(cpu_hdr_extra->bf_query_estimate__169))) {
          // EP node  8685
          // BDD node 171:if ((Eq (w32 0) (ReadLSB w32 (w32 0) bf_query_estimate__169))
          // EP node  10887
          // BDD node 172:if ((Ult (ReadLSB w32 (w32 0) vector_data__168) (w32 16))
          if ((value_6) < (16)) {
            // EP node  10888
            // BDD node 172:if ((Ult (ReadLSB w32 (w32 0) vector_data__168) (w32 16))
            // EP node  11234
            // BDD node 173:vector_return(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) allocated_index__145), value:(w64 1240134057984)[(Add w32 (w32 1) (ReadLSB w32 (w32 0) vector_data__168))])
            buffer_t vector_register_1251982962688_value_1(4);
            vector_register_1251982962688_value_1.set(0, 4, (1) + (value_6));
            state->vector_register_1251982962688.put(value_5, vector_register_1251982962688_value_1);
            // EP node  11414
            // BDD node 174:vector_borrow(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), val_out:(w64 1650005639168)[ -> (w64 1239884496896)])
            buffer_t value_7;
            state->vector_table_1253056708608.read((u16)(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull), value_7);
            // EP node  11687
            // BDD node 175:vector_return(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), value:(w64 1239884496896)[(ReadLSB w16 (w32 0) vector_data__174)])
            // EP node  12706
            // BDD node 179:FORWARD
            cpu_hdr->egress_dev = bswap16((u16)value_7.get(0, 2));
          } else {
            // EP node  10889
            // BDD node 172:if ((Ult (ReadLSB w32 (w32 0) vector_data__168) (w32 16))
            // EP node  11235
            // BDD node 180:vector_return(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) allocated_index__145), value:(w64 1240134057984)[(ReadLSB w32 (w32 0) vector_data__168)])
            // EP node  12331
            // BDD node 184:DROP
            result.forward = false;
          }
        } else {
          // EP node  8686
          // BDD node 171:if ((Eq (w32 0) (ReadLSB w32 (w32 0) bf_query_estimate__169))
          // EP node  8820
          // BDD node 185:vector_return(vector:(w64 1251982962688), index:(ReadLSB w32 (w32 0) allocated_index__145), value:(w64 1240134057984)[(ReadLSB w32 (w32 0) vector_data__168)])
          // EP node  8889
          // BDD node 186:vector_borrow(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), val_out:(w64 1650005639168)[ -> (w64 1239884496896)])
          buffer_t value_8;
          state->vector_table_1253056708608.read((u16)(bswap32(cpu_hdr_extra->DEVICE) & 0xffffull), value_8);
          // EP node  8959
          // BDD node 187:vector_return(vector:(w64 1253056708608), index:(ZExt w32 (ReadLSB w16 (w32 0) DEVICE)), value:(w64 1239884496896)[(ReadLSB w16 (w32 0) vector_data__186)])
          // EP node  9314
          // BDD node 191:FORWARD
          cpu_hdr->egress_dev = bswap16((u16)value_8.get(0, 2));
        }
      }
    } else {
      // EP node  6129
      // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
      // EP node  6130
      // BDD node 170:bf_set(bf:(w64 1248761733120), key:(w64 1649863032832)[(Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks))) -> (Concat w48 (Read w8 (w32 515) packet_chunks) (Concat w40 (Read w8 (w32 514) packet_chunks) (ReadLSB w32 (w32 268) packet_chunks)))])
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
