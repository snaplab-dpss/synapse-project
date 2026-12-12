/* -*- P4_16 -*- */

#include <core.p4>
#if __TARGET_TOFINO__ == 2
#include <t2na.p4>
#else
#include <tna.p4>
#endif

/*************************************************************************
 ************* C O N S T A N T S    A N D   T Y P E S  *******************
**************************************************************************/
const bit<16> ETHERTYPE_IPV4 = 0x0800;
const bit<8> TYPE_TCP = 6;
const bit<8> TYPE_UDP = 17;
const bit<16> ENTRY_SIZE = 2;
const bit<48> ABNORMAL_MARK = 0xABABABABABAB;

const bit<8> PKT_TYPE_NORMAL           = 1;
const bit<8> PKT_TYPE_RESUBMIT         = 2;
const bit<8> PKT_TYPE_MIRROR_NORMAL    = 3;
const bit<8> PKT_TYPE_MIRROR_ABNORMAL  = 4;

#define PACKET_STATS_INDEX_WIDTH        5 
#define PACKET_STATS_SIZE                1<<PACKET_STATS_INDEX_WIDTH
typedef bit<PACKET_STATS_INDEX_WIDTH>    tocpu_stats_index_t;
/*************************************************************************
 ***********************  H E A D E R S  *********************************
 *************************************************************************/

/*  Define all the headers the program will recognize             */
/*  The actual sets of headers processed by each gress can differ */

/* Standard ethernet header */
header ethernet_h {
    bit<48>   dst_addr;
    bit<48>   src_addr;
    bit<16>   ether_type;
}

header ipv4_h {
    bit<4>   version;
    bit<4>   ihl;
    bit<8>   diffserv;
    bit<16>  total_len;
    bit<16>  identification;
    bit<3>   flags;
    bit<13>  frag_offset;
    bit<8>   ttl;
    bit<8>   protocol;
    bit<16>  hdr_checksum;
    bit<32>  src_addr;
    bit<32>  dst_addr;
}

header ports_h {
    bit<16>  src_port;
    bit<16>  dst_port;
}

header common_header_h {
    bit<8>   type;
}

/*************************************************************************
 **************  I N G R E S S   P R O C E S S I N G   *******************
 *************************************************************************/
 
    /***********************  H E A D E R S  ************************/
header to_cpu_h {
    bit<8>   pkg_num;
    bit<16>  total_len;
    bit<8>   pkg_num2;
    bit<16>  total_len2;
}

header ing_port_mirror_h {
    bit<8>   type;
    bit<48>   dst_addr;
    bit<48>   src_addr;
    bit<16>   ether_type;
    bit<8>    pkg_num;
    bit<16>   total_len;
    bit<8>    pkg_num2;
    bit<16>   total_len2;
}

struct my_ingress_headers_t {
    common_header_h common;
    ethernet_h         cpu_ethernet;
    to_cpu_h        to_cpu;
    ethernet_h      ethernet;
    ipv4_h          ipv4;
    ports_h         ports;
}

// Limit to 64bit
header resubmit_t {
    bit<16> action_flag;  
    bit<16> total_len;
    bit<16> total_len2;
    bit<16> pkg_num_all;
}


    /******  G L O B A L   I N G R E S S   M E T A D A T A  *********/
#define HASH_KEY_SIZE          16
#define HASH_KEY_SIZE2         16

#define BIT_PKG_NUM2    0x1
#define BIT_TIMEOUT2    0x2
#define BIT_EMPTY2      0x4
#define BIT_PKG_NUM     0x8
#define BIT_TIMEOUT     0x10
#define BIT_BIHASH      0x20
#define BIT_EMPTY       0x40


struct my_ingress_metadata_t {
    resubmit_t         resubmit_data;
    bit<16>            action_flag;
    bit<32>            bihash2;
    bit<32>            his_bihash2;
    bit<16>            total_len;
    bit<16>            total_len2;
    bit<16>            total_len_writeback;
    bit<16>            total_len2_writeback;
    bit<8>             pkg_num;
    bit<8>             pkg_num2;
    bit<8>             pkg_num_writeback;
    bit<8>             pkg_num2_writeback;
    bit<32>            hash_index1_send;
    bit<32>            hash_index1_rece;
    bit<32>            hash_index2_send;
    bit<32>            hash_index2_rece;
    bit<HASH_KEY_SIZE> index;
    bit<HASH_KEY_SIZE2> index2;
    bit<32>            tstamp;
    bit<32>            tstamp_interval;
    bit<32>            tstamp_interval2;
    bit<1>             first_stream_end_flag;
    bit<1>             first_add_flag;
    bit<1>             first_update_flag;
    bit<1>             first_clear_flag;
    bit<1>             second_stream_end_flag;
    bit<1>             second_add_flag;
    bit<1>             second_update_flag;
    bit<1>             second_clear_flag;
    bit<8>             mirror_type;
    MirrorId_t         mirror_session;
    
}


    /***********************  P A R S E R  **************************/
parser IngressParser(packet_in                         pkt,
                     /* User */    
                     out my_ingress_headers_t          hdr,
                     out my_ingress_metadata_t         meta,
                     /* Intrinsic */
                     out ingress_intrinsic_metadata_t  ig_intr_md)
{
    /* This is a mandatory state, required by Tofino Architecture */
     state start {
        meta = {{0, 0, 0, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        pkt.extract(ig_intr_md);
        transition select(ig_intr_md.resubmit_flag){
            1: parse_resubmit;
            0: parse_normal;
        }
    }
    
    state parse_resubmit {
#if __TARGET_TOFINO__ == 2
        // The resubmit data sits in the first 64 bits of where the port metadata would be, which
        // is longer on this target: read it in place and skip the whole of it.
        meta.resubmit_data = pkt.lookahead<resubmit_t>();
        pkt.advance(PORT_METADATA_SIZE);
#else
        pkt.extract(meta.resubmit_data);
#endif
        meta.action_flag =  meta.resubmit_data.action_flag;
        meta.pkg_num = meta.resubmit_data.pkg_num_all[7:0];
        meta.total_len = meta.resubmit_data.total_len;
        meta.pkg_num2 = meta.resubmit_data.pkg_num_all[15:8];
        meta.total_len2 = meta.resubmit_data.total_len2;
        meta.mirror_session = 1;
        meta.mirror_type = 1;
        transition parse_ethernet;
    }

    state parse_normal {
        pkt.advance(PORT_METADATA_SIZE);
        meta.resubmit_data.action_flag = 0;
        transition parse_ethernet;
   }

    state parse_ethernet {
        pkt.extract(hdr.ethernet);
        transition select(hdr.ethernet.ether_type) {
            ETHERTYPE_IPV4:  parse_ipv4;
            default: reject;
        }
    }

    state parse_ipv4 {
        pkt.extract(hdr.ipv4);
        transition select(hdr.ipv4.protocol) {
            TYPE_TCP: parse_ports;
            TYPE_UDP: parse_ports;
            default: reject;
        }
    }

    state parse_ports {
        pkt.extract(hdr.ports);
        transition accept;
    }

}

    /***************** M A T C H - A C T I O N  *********************/
control IngressAI(
    /* User */
    inout my_ingress_headers_t                       hdr,
    inout my_ingress_metadata_t                      meta,
    /* Intrinsic */
    in    ingress_intrinsic_metadata_t               ig_intr_md,
    in    ingress_intrinsic_metadata_from_parser_t   ig_prsr_md,
    inout ingress_intrinsic_metadata_for_deparser_t  ig_dprsr_md,
    inout ingress_intrinsic_metadata_for_tm_t        ig_tm_md)
{
/* basic actions used in the following process */
    action drop(){
        ig_dprsr_md.drop_ctl = 0x1; // Drop packet.
        exit;
    }
    action set_submit(){
        ig_dprsr_md.resubmit_type = 0x2; // Drop packet.
        meta.resubmit_data.pkg_num_all[7:0] = meta.pkg_num;
        meta.resubmit_data.total_len = meta.total_len;
        meta.resubmit_data.pkg_num_all[15:8] = meta.pkg_num2;
        meta.resubmit_data.total_len2 = meta.total_len2;
    }
    
    action action_set_current_tstamp(){
        meta.resubmit_data.action_flag = 0x8000;
        meta.tstamp = ig_intr_md.ingress_mac_tstamp[47:16];
    }
    
    table set_current_tstamp{
        actions={
            action_set_current_tstamp;
        }
        const default_action = action_set_current_tstamp();
    }

    
    // Define hash bucket register
// First his_bihash2    ----------------------------
    const bit<32> ai_character_table_size = 1 << HASH_KEY_SIZE;
    Register<bit<32>, bit<HASH_KEY_SIZE>>(ai_character_table_size)  hash_first_bucket_bihash2;
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE>, bit<32>>(hash_first_bucket_bihash2) put_first_bucket_bihash2_action = {
        void apply(inout bit<32> value, out bit<32> return_value) {
            return_value = value;
            value = meta.bihash2;
        }
    };
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE>, bit<32>>(hash_first_bucket_bihash2) get_first_bucket_bihash2_action = {
        void apply(inout bit<32> value, out bit<32> return_value) {
            return_value = value;
        }
    };
    
    action first_bucket_bihash2_put_action(){
        put_first_bucket_bihash2_action.execute(meta.index);
    }    
    action first_bucket_bihash2_get_action(){
        meta.his_bihash2 = get_first_bucket_bihash2_action.execute(meta.index);
    }

// First pkgnum    ----------------------------
    Register<bit<8>, bit<HASH_KEY_SIZE>>(ai_character_table_size)  hash_first_bucket_pkgnum;
    RegisterAction<bit<8>, bit<HASH_KEY_SIZE>, bit<8>>(hash_first_bucket_pkgnum) put_first_bucket_pkgnum_action = {
        void apply(inout bit<8> value, out bit<8> return_value) {
            return_value = value;
            value = meta.pkg_num_writeback;
        }
    };
    RegisterAction<bit<8>, bit<HASH_KEY_SIZE>, bit<8>>(hash_first_bucket_pkgnum) get_first_bucket_pkgnum_action = {
        void apply(inout bit<8> value, out bit<8> return_value) {
            return_value = value;
        }
    };

    action first_bucket_pkgnum_put_action(){
        meta.pkg_num = put_first_bucket_pkgnum_action.execute(meta.index);
    }
    action first_bucket_pkgnum_get_action(){
        meta.pkg_num = get_first_bucket_pkgnum_action.execute(meta.index);
    }
    
// First totallen    ----------------------------
    Register<bit<16>, bit<HASH_KEY_SIZE>>(ai_character_table_size)  hash_first_bucket_totallen;
    RegisterAction<bit<16>, bit<HASH_KEY_SIZE>, bit<16>>(hash_first_bucket_totallen) put_first_bucket_totallen_action = {
        void apply(inout bit<16> value, out bit<16> return_value) {
            return_value = value;
            value = meta.total_len_writeback;
        }
    };
    RegisterAction<bit<16>, bit<HASH_KEY_SIZE>, bit<16>>(hash_first_bucket_totallen) get_first_bucket_totallen_action = {
        void apply(inout bit<16> value, out bit<16> return_value) {
            return_value = value;
        }
    };

    action first_bucket_totallen_put_action(){
        meta.total_len = put_first_bucket_totallen_action.execute(meta.index);
    }
    action first_bucket_totallen_get_action(){
        meta.total_len = get_first_bucket_totallen_action.execute(meta.index);
    }
    
// First tstamp    ----------------------------    
    Register<bit<32>, bit<HASH_KEY_SIZE>>(ai_character_table_size)  hash_first_bucket_tstamp;
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE>, bit<32>>(hash_first_bucket_tstamp) put_first_bucket_tstamp_action = {
        void apply(inout bit<32> value, out bit<32> return_value) {
            return_value = value;
            value = meta.tstamp;
        }
    };
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE>, bit<32>>(hash_first_bucket_tstamp) get_first_bucket_tstamp_action = {
        void apply(inout bit<32> value, out bit<32> return_value) {
            return_value = meta.tstamp - value;
        }
    };

    action first_bucket_tstamp_put_action(){
        put_first_bucket_tstamp_action.execute(meta.index);
    }
    action first_bucket_tstamp_get_action(){
        meta.tstamp_interval = get_first_bucket_tstamp_action.execute(meta.index);
    }

// Second pkgnum    ----------------------------  
    Register<bit<8>, bit<HASH_KEY_SIZE2>>(ai_character_table_size)  hash_second_bucket_pkgnum;
    RegisterAction<bit<8>, bit<HASH_KEY_SIZE2>, bit<8>>(hash_second_bucket_pkgnum) put_second_bucket_pkgnum_action = {
        void apply(inout bit<8> value, out bit<8> return_value) {
            return_value = value;
            value = meta.pkg_num2_writeback;
        }
    };
    RegisterAction<bit<8>, bit<HASH_KEY_SIZE2>, bit<8>>(hash_second_bucket_pkgnum) get_second_bucket_pkgnum_action = {
        void apply(inout bit<8> value, out bit<8> return_value) {
            return_value = value;
        }
    };
    
    action second_bucket_pkgnum_put_action(){
        meta.pkg_num2 = put_second_bucket_pkgnum_action.execute(meta.index2);
        
    }
    action second_bucket_pkgnum_get_action(){
        meta.pkg_num2 = get_second_bucket_pkgnum_action.execute(meta.index2);
    }
    
// Second totallen    ----------------------------  
    Register<bit<16>, bit<HASH_KEY_SIZE2>>(ai_character_table_size)  hash_second_bucket_totallen;
    RegisterAction<bit<16>, bit<HASH_KEY_SIZE2>, bit<16>>(hash_second_bucket_totallen) put_second_bucket_totallen_action = {
        void apply(inout bit<16> value, out bit<16> return_value) {
            return_value = value;
            value = meta.total_len2_writeback;
        }
    };
    RegisterAction<bit<16>, bit<HASH_KEY_SIZE2>, bit<16>>(hash_second_bucket_totallen) get_second_bucket_totallen_action = {
        void apply(inout bit<16> value, out bit<16> return_value) {
            return_value = value;
        }
    };

    action second_bucket_totallen_put_action(){
        meta.total_len2 = put_second_bucket_totallen_action.execute(meta.index2);
    }
    action second_bucket_totallen_get_action(){
        meta.total_len2 = get_second_bucket_totallen_action.execute(meta.index2);
    }

// Second tstamp    ----------------------------      
    Register<bit<32>, bit<HASH_KEY_SIZE2>>(ai_character_table_size)  hash_second_bucket_tstamp;
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE2>, bit<32>>(hash_second_bucket_tstamp) put_second_bucket_tstamp_action = {
        void apply(inout bit<32> value, out bit<32> return_value) {
            return_value = value;
            value = meta.tstamp;
        }
    };
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE2>, bit<32>>(hash_second_bucket_tstamp) get_second_bucket_tstamp_action = {
        void apply(inout bit<32> value, out bit<32> return_value) {
            return_value = meta.tstamp - value;
        }
    };

    action second_bucket_tstamp_put_action(){
        put_second_bucket_tstamp_action.execute(meta.index2);
    }
    action second_bucket_tstamp_get_action(){
        meta.tstamp_interval2 = get_second_bucket_tstamp_action.execute(meta.index2);
    }

    table put_first_bucket_bihash2_table {
        actions = {
                first_bucket_bihash2_put_action;
        }
        size = 8;
        default_action = first_bucket_bihash2_put_action;
    }

    table put_first_bucket_pkgnum_table {
        actions = {
                first_bucket_pkgnum_put_action;
        }
        size = 8;
        default_action = first_bucket_pkgnum_put_action;
    }
    table put_first_bucket_totallen_table {
        actions = {
                first_bucket_totallen_put_action;
        }
        size = 8;
        default_action = first_bucket_totallen_put_action;
    }
    table put_first_bucket_tstamp_table {
        actions = {
                first_bucket_tstamp_put_action;
        }
        size = 8;
        default_action = first_bucket_tstamp_put_action;
    }
    

    table put_second_bucket_pkgnum_table {
        actions = {
                second_bucket_pkgnum_put_action;
        }
        size = 8;
        default_action = second_bucket_pkgnum_put_action;
    }
    table put_second_bucket_totallen_table {
        actions = {
                second_bucket_totallen_put_action;
        }
        size = 8;
        default_action = second_bucket_totallen_put_action;
    }
    table put_second_bucket_tstamp_table {
        actions = {
                second_bucket_tstamp_put_action;
        }
        size = 8;
        default_action = second_bucket_tstamp_put_action;
    }    

    table get_first_bucket_bihash2_table {
        actions = {
                first_bucket_bihash2_get_action;
        }
        size = 8;
        default_action = first_bucket_bihash2_get_action;
    }
    table get_first_bucket_pkgnum_table {
        actions = {
                first_bucket_pkgnum_get_action;
        }
        size = 8;
        default_action = first_bucket_pkgnum_get_action;
    }
    table get_first_bucket_totallen_table {
        actions = {
                first_bucket_totallen_get_action;
        }
        size = 8;
        default_action = first_bucket_totallen_get_action;
    }
    table get_first_bucket_tstamp_interval_table {
        actions={
                first_bucket_tstamp_get_action;
        }
        size = 8;
        default_action = first_bucket_tstamp_get_action;
    }
    
    table get_second_bucket_pkgnum_table {
        actions = {
                second_bucket_pkgnum_get_action;
        }
        size = 8;
        default_action = second_bucket_pkgnum_get_action;
    }
    table get_second_bucket_totallen_table {
        actions = {
                second_bucket_totallen_get_action;
        }
        size = 8;
        default_action = second_bucket_totallen_get_action;
    }
    table get_second_bucket_tstamp_interval_table {
        actions={
                second_bucket_tstamp_get_action;
        }
        size = 8;
        default_action = second_bucket_tstamp_get_action;
    }
      
/* 2, first hash index calculate */
    Hash<bit<32>>(HashAlgorithm_t.CRC32) hash_first_send_key;
    CRCPolynomial<bit<32>>(32w0x04C11DB7, 
                           false, 
                           false, 
                           false, 
                           32w0xFFFFFFFF,
                           32w0xFFFFFFFF
                           ) poly_send;
    Hash<bit<32>>(HashAlgorithm_t.CUSTOM, poly_send) hash_second_send_key;
    action do_hash_send() {                                  
        meta.hash_index1_send = hash_first_send_key.get( {hdr.ipv4.protocol,  hdr.ipv4.src_addr,  hdr.ports.src_port} ); 
    }  
    action do_hash_send2() {                                  
        meta.hash_index2_send = hash_second_send_key.get( {hdr.ipv4.protocol,  hdr.ipv4.src_addr,  hdr.ports.src_port} ); 
    } 

    table calc_hash_index_send_key {
        actions = { 
            do_hash_send;
        }    
        size = 8;
        const default_action = do_hash_send();   
    }

    table calc_hash_index_send_key2 {
        actions = { 
            do_hash_send2;
        }    
        size = 8;
        const default_action = do_hash_send2();   
    }
    
    Hash<bit<32>>(HashAlgorithm_t.CRC32) hash_first_recv_key;
    CRCPolynomial<bit<32>>(32w0x04C11DB7, 
                           false, 
                           false, 
                           false, 
                           32w0xFFFFFFFF,
                           32w0xFFFFFFFF
                           ) poly_recv;
    Hash<bit<32>>(HashAlgorithm_t.CUSTOM, poly_recv) hash_second_recv_key;
    action do_hash_recv() {                                  
        meta.hash_index1_rece = hash_first_recv_key.get( { hdr.ipv4.protocol,  hdr.ipv4.dst_addr,  hdr.ports.dst_port} ); 
    } 
    action do_hash_recv2() {                                  
        meta.hash_index2_rece = hash_second_recv_key.get( { hdr.ipv4.protocol,  hdr.ipv4.dst_addr,  hdr.ports.dst_port} ); 
    } 

    table calc_hash_index_recv_key {
        actions = { 
            do_hash_recv;
        }    
        size = 8;        
        const default_action = do_hash_recv();   
    }
    table calc_hash_index_recv_key2 {
        actions = { 
            do_hash_recv2;
        }    
        size = 8;        
        const default_action = do_hash_recv2();   
    }
    
    // define a custom hash func with CRC polynomial parameters of crc32-bzip2
    CRCPolynomial<bit<32>>(32w0x04C11DB7, 
                           false, 
                           false, 
                           false, 
                           32w0xFFFFFFFF,
                           32w0xFFFFFFFF
                           ) poly2;
    @symmetric("hdr.ipv4.src_addr", "hdr.ipv4.dst_addr")
    @symmetric("hdr.ports.src_port", "hdr.ports.dst_port")
    Hash<bit<32>>(HashAlgorithm_t.CUSTOM, poly2) hash_first_bihash2;
    action do_calc_hash_bihash2() {
        meta.bihash2 = hash_first_bihash2.get({hdr.ipv4.src_addr, hdr.ipv4.dst_addr, hdr.ports.src_port,  hdr.ports.dst_port, hdr.ipv4.protocol});
    }
    
    table calc_hash_bihash2 {
        actions = { 
            do_calc_hash_bihash2;
        }         
        size = 8;            
        const default_action = do_calc_hash_bihash2();   
    }
    
/* 3, read exist first hash bucket and determine wether is new */
    action do_stream_index_action() {   
        meta.index = (bit<HASH_KEY_SIZE>)meta.hash_index1_rece ^ (bit<HASH_KEY_SIZE>)meta.hash_index1_send;
        meta.index2 = (bit<HASH_KEY_SIZE2>)meta.hash_index2_rece ^ (bit<HASH_KEY_SIZE2>)meta.hash_index2_send;
     }  
    
//    @pragma stage 1
    table calc_all_stream_index {
        actions = { 
            do_stream_index_action;
        }    
        size = 8;            
        const default_action = do_stream_index_action();   
    }
    
/* 4, read and write in resubmit pipeline */
    action first_bucket_add() {
        meta.first_add_flag = 1;
        meta.pkg_num_writeback = 1;
        meta.total_len_writeback = hdr.ipv4.total_len;
    }
    action first_bucket_add_first_stream_end(){
        meta.first_stream_end_flag = 1;
        meta.first_add_flag = 1;
        meta.pkg_num_writeback = 1;
        meta.total_len_writeback = hdr.ipv4.total_len;
    }
    action first_bucket_clear_first_stream_end() {
        meta.first_stream_end_flag = 1;
        meta.first_add_flag = 1;
        meta.first_clear_flag = 1;
        meta.pkg_num_writeback = 0;
        meta.total_len_writeback = 0;
    }
    action first_bucket_update() {
        meta.first_add_flag = 1;
        meta.pkg_num_writeback = meta.pkg_num + 1;
        meta.total_len_writeback = meta.total_len + hdr.ipv4.total_len;
    }
    action first_bucket_add_all_stream_end() {
        meta.first_stream_end_flag = 1;
        meta.second_stream_end_flag = 1;
        meta.first_add_flag = 1;
        meta.pkg_num_writeback = 1;
        meta.total_len_writeback = hdr.ipv4.total_len;
    }
    action first_bucket_clear_first_stream_end_second_bucket_add() {
        meta.first_stream_end_flag = 1;
        meta.first_add_flag = 1;
        meta.first_clear_flag = 1;
        meta.pkg_num_writeback = 0;
        meta.total_len_writeback = 0;
        meta.second_add_flag = 1;
        meta.pkg_num2_writeback = 1;
        meta.total_len2_writeback = hdr.ipv4.total_len;        
    }
    action second_bucket_add() {
        meta.second_add_flag = 1;
        meta.pkg_num2_writeback = 1;
        meta.total_len2_writeback = hdr.ipv4.total_len;
    }
    action second_bucket_add_second_stream_end() {
        meta.second_stream_end_flag = 1;
        meta.second_add_flag = 1;
        meta.pkg_num2_writeback = 1;
        meta.total_len2_writeback = hdr.ipv4.total_len;
    }
    action second_bucket_clear_second_stream_end() {
        meta.second_stream_end_flag = 1;
        meta.second_add_flag = 1;
        meta.second_clear_flag = 1;
        meta.pkg_num2_writeback = 0;
        meta.total_len2_writeback = 0;
    }
    action second_bucket_update() {
        meta.second_add_flag = 1;
        meta.pkg_num2_writeback = meta.pkg_num2 + 1;
        meta.total_len2_writeback = meta.total_len2 + hdr.ipv4.total_len;       
    }

//    @pragma stage 1
    table resubmit_action {
        key = {
            meta.action_flag : ternary;
        }
        
        actions = {
            first_bucket_add;
            first_bucket_add_first_stream_end;
            first_bucket_clear_first_stream_end;
            first_bucket_update;
            first_bucket_add_all_stream_end;
            first_bucket_clear_first_stream_end_second_bucket_add;
            second_bucket_add;
            second_bucket_add_second_stream_end;
            second_bucket_clear_second_stream_end;
            second_bucket_update;
            drop;
        }
        
        size = 32;
        const default_action = drop;   
        const entries = {
            // The first bucket's slot is the flow's to use if its holder has gone silent (or it
            // never had one), or if the flow is the holder: a burst that is over (silence, or
            // full) makes way for a new one that starts with this packet.
            16w0x0010 &&& 16w0x7C10: first_bucket_add_first_stream_end();
            16w0x0028 &&& 16w0x7C38: first_bucket_add_first_stream_end();
            16w0x0020 &&& 16w0x7C38: first_bucket_update();
            // Otherwise the slot is another flow's, and the packet goes to the second bucket.
            16w0x0004 &&& 16w0x7C04: second_bucket_add();
            16w0x0002 &&& 16w0x7C06: second_bucket_add_second_stream_end();
            16w0x0001 &&& 16w0x7C07: second_bucket_add_second_stream_end();
            16w0x0000 &&& 16w0x7C07: second_bucket_update();
        }
    }

    action notin_one_second() {
        meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_TIMEOUT;
    }
    action notin_one_second2() {
        meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_TIMEOUT2;
    }
    action in_one_second2(){
    }

//    @pragma stage 9
    table detect_timeout_table {
        key = {
            meta.tstamp_interval: ternary;
        }
        actions = {
            notin_one_second; 
            NoAction;
        }
        size = 32;
        const default_action = NoAction;
        const entries = {
                32w0x80000000 &&& 32w0x80000000: notin_one_second();
                32w0x40000000 &&& 32w0x40000000: notin_one_second();
                32w0x20000000 &&& 32w0x20000000: notin_one_second();
                32w0x10000000 &&& 32w0x10000000: notin_one_second();
                32w0x08000000 &&& 32w0x08000000: notin_one_second();
                32w0x04000000 &&& 32w0x04000000: notin_one_second();
                32w0x02000000 &&& 32w0x02000000: notin_one_second();
                32w0x01000000 &&& 32w0x01000000: notin_one_second();
                32w0x00800000 &&& 32w0x00800000: notin_one_second();
                32w0x00400000 &&& 32w0x00400000: notin_one_second();
                32w0x00200000 &&& 32w0x00200000: notin_one_second();
                32w0x00100000 &&& 32w0x00100000: notin_one_second();
                32w0x00080000 &&& 32w0x00080000: notin_one_second();
                32w0x00040000 &&& 32w0x00040000: notin_one_second();
                32w0x00020000 &&& 32w0x00020000: notin_one_second();
                32w0x00010000 &&& 32w0x00010000: notin_one_second();
                32w0x00008000 &&& 32w0x00008000: notin_one_second();
                32w0x00004000 &&& 32w0x00004000: notin_one_second();
                32w0x00003C00 &&& 32w0x00003C00: notin_one_second();
                32w0x00003BC0 &&& 32w0x00003FC0: notin_one_second();
                32w0x00003BB0 &&& 32w0x00003FF0: notin_one_second();
                32w0x00003BA0 &&& 32w0x00003FF0: notin_one_second();
                32w0x00003B9B &&& 32w0x00003FFF: notin_one_second();
                32w0x00003B9C &&& 32w0x00003FFF: notin_one_second();
                32w0x00003B9D &&& 32w0x00003FFF: notin_one_second();
                32w0x00003B9E &&& 32w0x00003FFF: notin_one_second();
                32w0x00003B9F &&& 32w0x00003FFF: notin_one_second();
        }
    }
    
//    @pragma stage 9
    table detect_timeout_table2 {
        key = {
            meta.tstamp_interval2 : ternary;
        }
        actions = {
            notin_one_second2; 
            NoAction;
        }
        size = 32;
        const default_action = NoAction;
        const entries = {
                32w0x80000000 &&& 32w0x80000000: notin_one_second2();
                32w0x40000000 &&& 32w0x40000000: notin_one_second2();
                32w0x20000000 &&& 32w0x20000000: notin_one_second2();
                32w0x10000000 &&& 32w0x10000000: notin_one_second2();
                32w0x08000000 &&& 32w0x08000000: notin_one_second2();
                32w0x04000000 &&& 32w0x04000000: notin_one_second2();
                32w0x02000000 &&& 32w0x02000000: notin_one_second2();
                32w0x01000000 &&& 32w0x01000000: notin_one_second2();
                32w0x00800000 &&& 32w0x00800000: notin_one_second2();
                32w0x00400000 &&& 32w0x00400000: notin_one_second2();
                32w0x00200000 &&& 32w0x00200000: notin_one_second2();
                32w0x00100000 &&& 32w0x00100000: notin_one_second2();
                32w0x00080000 &&& 32w0x00080000: notin_one_second2();
                32w0x00040000 &&& 32w0x00040000: notin_one_second2();
                32w0x00020000 &&& 32w0x00020000: notin_one_second2();
                32w0x00010000 &&& 32w0x00010000: notin_one_second2();
                32w0x00008000 &&& 32w0x00008000: notin_one_second2();
                32w0x00004000 &&& 32w0x00004000: notin_one_second2();
                32w0x00003C00 &&& 32w0x00003C00: notin_one_second2();
                32w0x00003BC0 &&& 32w0x00003FC0: notin_one_second2();
                32w0x00003BB0 &&& 32w0x00003FF0: notin_one_second2();
                32w0x00003BA0 &&& 32w0x00003FF0: notin_one_second2();
                32w0x00003B9B &&& 32w0x00003FFF: notin_one_second2();
                32w0x00003B9C &&& 32w0x00003FFF: notin_one_second2();
                32w0x00003B9D &&& 32w0x00003FFF: notin_one_second2();
                32w0x00003B9E &&& 32w0x00003FFF: notin_one_second2();
                32w0x00003B9F &&& 32w0x00003FFF: notin_one_second2();
        }
    }
    
    action stream_character_abnormal() {
        hdr.ethernet.src_addr = ABNORMAL_MARK;
    }

    action stream_character_normal() {
    }

    table detect_abnormal_stream {
        key = {
            meta.first_stream_end_flag : exact;
            meta.second_stream_end_flag : exact;
            hdr.ipv4.protocol : exact;
            meta.pkg_num : range;
            meta.total_len : range;
            meta.pkg_num2 : range;
            meta.total_len2 : range;
        }
        actions = {
            stream_character_abnormal;
            stream_character_normal;
        }
        size = 256;
        const default_action = stream_character_abnormal;
    }
        
    action first_bucket_equal_zero() {
        meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_EMPTY;
    }
    action first_bucket_bigger_fourty() {
        meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_PKG_NUM;
    }
    action second_bucket_equal_zero() {
        meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_EMPTY2;
    }
    action second_bucket_bigger_fourty() {
        meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_PKG_NUM2;
    }
    
    table first_bucket_pktnum {
        key = {
            meta.pkg_num : exact;
        }
        actions = {
            first_bucket_equal_zero; 
            first_bucket_bigger_fourty;
            NoAction;
        }
        size = 128;
        const default_action = first_bucket_bigger_fourty;
        const entries = {
            ( 0 ) : first_bucket_equal_zero();
            ( 1 ) : NoAction();
            ( 2 ) : NoAction();
            ( 3 ) : NoAction();
            ( 4 ) : NoAction();
            ( 5 ) : NoAction();
            ( 6 ) : NoAction();
            ( 7 ) : NoAction();
            ( 8 ) : NoAction();
            ( 9 ) : NoAction();
            ( 10 ) : NoAction();
            ( 11 ) : NoAction();
            ( 12 ) : NoAction();
            ( 13 ) : NoAction();
        }
    }
    
    table second_bucket_pktnum {
        key = {
            meta.pkg_num2 : exact;
        }
        actions = {
            second_bucket_equal_zero; 
            second_bucket_bigger_fourty;
            NoAction;
        }
        size = 128;
        const default_action = second_bucket_bigger_fourty;
        const entries = {
            ( 0 ) : second_bucket_equal_zero();
            ( 1 ) : NoAction();
            ( 2 ) : NoAction();
            ( 3 ) : NoAction();
            ( 4 ) : NoAction();
            ( 5 ) : NoAction();
            ( 6 ) : NoAction();
            ( 7 ) : NoAction();
            ( 8 ) : NoAction();
            ( 9 ) : NoAction();
            ( 10 ) : NoAction();
            ( 11 ) : NoAction();
            ( 12 ) : NoAction();
            ( 13 ) : NoAction();
        }
    }
    
/* 5, Main Pipeline  */
    apply {
        // stage 0
        set_current_tstamp.apply();
        calc_hash_index_send_key.apply();
        calc_hash_index_send_key2.apply();
        calc_hash_index_recv_key.apply();
        calc_hash_index_recv_key2.apply();
        calc_hash_bihash2.apply();
        // stage 1
        calc_all_stream_index.apply();
            
        if(meta.action_flag == 0) {
            // Get all data in first bucket and save to meta
            get_first_bucket_bihash2_table.apply();
            get_first_bucket_pkgnum_table.apply();
            get_first_bucket_totallen_table.apply();
            get_first_bucket_tstamp_interval_table.apply();
            
            // Get data(pkgnum, total_len, timestamp) in second bucket and save to meta
            get_second_bucket_pkgnum_table.apply();
            get_second_bucket_totallen_table.apply();
            get_second_bucket_tstamp_interval_table.apply();
          
            if (meta.his_bihash2 == meta.bihash2) {
                meta.resubmit_data.action_flag = meta.resubmit_data.action_flag | BIT_BIHASH;
            }

            first_bucket_pktnum.apply();
            second_bucket_pktnum.apply();
            
            detect_timeout_table.apply();
            detect_timeout_table2.apply();
            set_submit();
        } else {
            ig_dprsr_md.resubmit_type = 0;
            ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;
            resubmit_action.apply();
            
            if(meta.first_add_flag == 1){       
                if(meta.first_clear_flag == 0) {
                    put_first_bucket_bihash2_table.apply();
                }
                put_first_bucket_pkgnum_table.apply();
                put_first_bucket_totallen_table.apply();
                put_first_bucket_tstamp_table.apply();
            }

            if(meta.second_add_flag == 1){     
                put_second_bucket_pkgnum_table.apply();
                put_second_bucket_totallen_table.apply();
                put_second_bucket_tstamp_table.apply();
            }
            detect_abnormal_stream.apply();
        }
    }
}

    /*********************  D E P A R S E R  ************************/

control IngressDeparser(packet_out pkt,
    /* User */
    inout my_ingress_headers_t                       hdr,
    in    my_ingress_metadata_t                      meta,
    /* Intrinsic */
    in    ingress_intrinsic_metadata_for_deparser_t  ig_dprsr_md)
{
    Resubmit() resubmit;
    apply {
        if (ig_dprsr_md.resubmit_type == 2) {
           resubmit.emit(meta.resubmit_data);
        }
        pkt.emit(hdr);
    }
}


/*************************************************************************
 ****************  E G R E S S   P R O C E S S I N G   *******************
 *************************************************************************/

    /***********************  H E A D E R S  ************************/

    /********  G L O B A L   E G R E S S   M E T A D A T A  *********/

struct my_egress_metadata_t {
    common_header_h common;
    ethernet_h      cpu_ethernet;
    to_cpu_h        to_cpu;
}

struct my_egress_headers_t {
    
}


    /***********************  P A R S E R  **************************/

parser EgressParser(packet_in        pkt,
    /* User */
    out my_egress_headers_t          hdr,
    out my_egress_metadata_t         meta,
    /* Intrinsic */
    out egress_intrinsic_metadata_t  eg_intr_md)
{
    /* This is a mandatory state, required by Tofino Architecture */
    state start {
        pkt.extract(eg_intr_md);

        transition accept;
    }
    
    state parse_bridge {
        pkt.extract(meta.common);

        transition select(meta.common.type) {
            PKT_TYPE_MIRROR_ABNORMAL: parse_cpu_header;
            PKT_TYPE_MIRROR_NORMAL: parse_abnormal_header;
            PKT_TYPE_NORMAL:    parse_normal;
            default: accept;
        }
    }
    
    state parse_cpu_header {
        transition accept;
    }
    state parse_abnormal_header {
        pkt.extract(meta.cpu_ethernet);
        pkt.extract(meta.to_cpu);
        
        transition accept;
    }
    
    state parse_normal{
        transition accept;
    }
}

    /***************** M A T C H - A C T I O N  *********************/

control EgressAI(
    /* User */
    inout my_egress_headers_t                          hdr,
    inout my_egress_metadata_t                         meta,
    /* Intrinsic */    
    in    egress_intrinsic_metadata_t                  eg_intr_md,
    in    egress_intrinsic_metadata_from_parser_t      eg_prsr_md,
    inout egress_intrinsic_metadata_for_deparser_t     eg_dprsr_md,
    inout egress_intrinsic_metadata_for_output_port_t  eg_oport_md)
{
//    action send_to_cpu(){
//        hdr.cpu_ethernet.setValid();
//        hdr.cpu_ethernet.dst_addr    = 0xFFFFFFFFFFFF;
//        hdr.cpu_ethernet.src_addr    = 0xABABABABABAB;
//        hdr.cpu_ethernet.ether_type    = 0xDEAD;
//        
//        hdr.to_cpu.setValid();
//        hdr.to_cpu.ingress_port = meta.ingress_port;
//        hdr.to_cpu.pkg_num = meta.pkg_num;
//        hdr.to_cpu.total_len = meta.total_len;
//        hdr.to_cpu.ingress_mac_tstamp = meta.ingress_mac_tstamp;
//    }
    apply {
        // if to cpu, Add a layer of ehternet encapsulation
//        hdr.common.setInvalid();

//        if(eg_intr_md.egress_rid != 0 || eg_intr_md.egress_rid_first != 1){  
//            hdr.to_cpu.setInvalid();
//            hdr.cpu_ethernet.setInvalid();
//        }
    }
}

    /*********************  D E P A R S E R  ************************/

control EgressDeparser(packet_out pkt,
    /* User */
    inout my_egress_headers_t                       hdr,
    in    my_egress_metadata_t                      meta,
    /* Intrinsic */
    in    egress_intrinsic_metadata_for_deparser_t  eg_dprsr_md,
    in      egress_intrinsic_metadata_t eg_intr_md) 
{
    apply {
//        pkt.emit(hdr);
    }
}


/************ F I N A L   P A C K A G E ******************************/
Pipeline(
    IngressParser(),
    IngressAI(),
    IngressDeparser(),
    EgressParser(),
    EgressAI(),
    EgressDeparser()
) pipe;

Switch(pipe) main;
