/* -*- P4_16 -*- */

#include <core.p4>
#include <tna.p4>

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


#define HASH_KEY_SIZE          16
#define HASH_KEY_SIZE2         16

// 1 s in ticks of ingress_mac_tstamp[47:16] (65.536 us).
const bit<32> TIMEOUT = 15259;
// A row's count and total length in one 32-bit entry: count in [31:24], length in [23:0].
const bit<32> ONE_PACKET = 32w0x01000000;
const bit<32> FULL_BURST = 32w0x0E000000;

struct row_t {
    bit<32> fingerprint;
    bit<32> time;
}

struct my_ingress_metadata_t {
    bit<32>            bihash2;
    bit<16>            total_len;
    bit<16>            total_len2;
    bit<8>             pkg_num;
    bit<8>             pkg_num2;
    bit<32>            hash_index1_send;
    bit<32>            hash_index1_rece;
    bit<32>            hash_index2_send;
    bit<32>            hash_index2_rece;
    bit<HASH_KEY_SIZE> index;
    bit<HASH_KEY_SIZE2> index2;
    bit<32>            tstamp;
    bit<32>            increment;
    bit<4>             first_outcome;
    bit<8>             second_expired;
    bit<32>            first_before;
    bit<32>            second_before;
    bit<1>             first_stream_end_flag;
    bit<1>             second_stream_end_flag;
}

parser IngressParser(packet_in                         pkt,
                     out my_ingress_headers_t          hdr,
                     out my_ingress_metadata_t         meta,
                     out ingress_intrinsic_metadata_t  ig_intr_md)
{
    state start {
        // Tofino does not zero metadata: the bucket a packet does not use still keys the whitelist.
        meta.pkg_num = 0;
        meta.total_len = 0;
        meta.pkg_num2 = 0;
        meta.total_len2 = 0;
        meta.first_stream_end_flag = 0;
        meta.second_stream_end_flag = 0;
        pkt.extract(ig_intr_md);
        pkt.advance(PORT_METADATA_SIZE);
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


control IngressAI(
    inout my_ingress_headers_t                       hdr,
    inout my_ingress_metadata_t                      meta,
    in    ingress_intrinsic_metadata_t               ig_intr_md,
    in    ingress_intrinsic_metadata_from_parser_t   ig_prsr_md,
    inout ingress_intrinsic_metadata_for_deparser_t  ig_dprsr_md,
    inout ingress_intrinsic_metadata_for_tm_t        ig_tm_md)
{
    action action_set_current_tstamp(){
        meta.tstamp = ig_intr_md.ingress_mac_tstamp[47:16];
        meta.increment = ONE_PACKET | (bit<32>)hdr.ipv4.total_len;
    }

    table set_current_tstamp{
        actions = { action_set_current_tstamp; }
        const default_action = action_set_current_tstamp();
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

    // First bucket: a row is a flow's fingerprint and the time of its last packet. The flow uses the
    // row if it holds it or the holder has been silent for TIMEOUT, and then holds it.
#define TAKE_FIRST_BUCKET(reg)                                       \
        void apply(inout row_t value, out bit<4> outcome) {      \
            bool holder = value.fingerprint == meta.bihash2;     \
            bool silent = meta.tstamp - value.time >= TIMEOUT;   \
            outcome = this.predicate(holder, silent);            \
            if (holder || silent) {                              \
                value.fingerprint = meta.bihash2;                \
                value.time = meta.tstamp;                        \
            }                                                    \
        }
    Register<row_t, bit<HASH_KEY_SIZE>>(1 << HASH_KEY_SIZE) first_bucket_owner;
    RegisterAction<row_t, bit<HASH_KEY_SIZE>, bit<4>>(first_bucket_owner) take_first_bucket = { TAKE_FIRST_BUCKET(first_bucket_owner) };
    action do_take_first_bucket() { meta.first_outcome = take_first_bucket.execute(meta.index); }

    // A burst's count and total length; the burst is over when its holder went silent or it holds
    // 14 packets, and the packet that finds it over starts the next one.
    Register<bit<32>, bit<HASH_KEY_SIZE>>(1 << HASH_KEY_SIZE) first_bucket_burst;
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE>, bit<32>>(first_bucket_burst) count_first_bucket = {
        void apply(inout bit<32> value, out bit<32> before) {
            before = value;
            if (meta.first_outcome >= 4 || value >= FULL_BURST) {
                value = meta.increment;
            } else {
                value = value + meta.increment;
            }
        }
    };
    action do_count_first_bucket() { meta.first_before = count_first_bucket.execute(meta.index); }

    Register<bit<32>, bit<HASH_KEY_SIZE2>>(1 << HASH_KEY_SIZE2) second_bucket_time;
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE2>, bit<8>>(second_bucket_time) touch_second_bucket = {
        void apply(inout bit<32> value, out bit<8> expired) {
            if (meta.tstamp - value >= TIMEOUT) {
                expired = 1;
            } else {
                expired = 0;
            }
            value = meta.tstamp;
        }
    };
    action do_touch_second_bucket() { meta.second_expired = touch_second_bucket.execute(meta.index2); }

    Register<bit<32>, bit<HASH_KEY_SIZE2>>(1 << HASH_KEY_SIZE2) second_bucket_burst;
    RegisterAction<bit<32>, bit<HASH_KEY_SIZE2>, bit<32>>(second_bucket_burst) count_second_bucket = {
        void apply(inout bit<32> value, out bit<32> before) {
            before = value;
            if (meta.second_expired == 1 || value >= FULL_BURST) {
                value = meta.increment;
            } else {
                value = value + meta.increment;
            }
        }
    };
    action do_count_second_bucket() { meta.second_before = count_second_bucket.execute(meta.index2); }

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

    apply {
        set_current_tstamp.apply();
        calc_hash_index_send_key.apply();
        calc_hash_index_send_key2.apply();
        calc_hash_index_recv_key.apply();
        calc_hash_index_recv_key2.apply();
        calc_hash_bihash2.apply();
        calc_all_stream_index.apply();
        ig_tm_md.ucast_egress_port = ig_intr_md.ingress_port;

        do_take_first_bucket();
        if (meta.first_outcome != 1) {
            do_count_first_bucket();
            meta.pkg_num = meta.first_before[31:24];
            meta.total_len = meta.first_before[15:0];
            if (meta.first_outcome >= 4 || meta.first_before >= FULL_BURST) {
                meta.first_stream_end_flag = 1;
            }
        } else {
            do_touch_second_bucket();
            do_count_second_bucket();
            meta.pkg_num2 = meta.second_before[31:24];
            meta.total_len2 = meta.second_before[15:0];
            if (meta.pkg_num2 != 0 && (meta.second_expired == 1 || meta.second_before >= FULL_BURST)) {
                meta.second_stream_end_flag = 1;
            }
        }
        detect_abnormal_stream.apply();
    }
}

control IngressDeparser(packet_out pkt,
    inout my_ingress_headers_t                       hdr,
    in    my_ingress_metadata_t                      meta,
    in    ingress_intrinsic_metadata_for_deparser_t  ig_dprsr_md)
{
    apply {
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
