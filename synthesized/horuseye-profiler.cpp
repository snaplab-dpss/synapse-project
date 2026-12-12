#ifdef __cplusplus
extern "C" {
#endif
#include <lib/state/map.h>
#include <lib/state/vector.h>
#include <lib/state/double-chain.h>
#include <lib/state/cht.h>
#include <lib/state/cms.h>
#include <lib/state/bloom-filter.h>
#include <lib/state/token-bucket.h>
#include <lib/state/lpm.h>
#include <lib/state/cache.h>
#include <lib/state/decision-tree.h>

#include <lib/util/math.h>
#include <lib/util/expirator.h>
#include <lib/util/packet-io.h>
#include <lib/util/dns_hdr.h>
#include <lib/util/tcpudp_hdr.h>
#include <lib/util/time.h>
#ifdef __cplusplus
}
#endif

#include <rte_ether.h>
#include <rte_ip.h>
#include <rte_udp.h>

#include <rte_cycles.h>
#include <rte_eal.h>
#include <rte_ethdev.h>
#include <rte_lcore.h>
#include <rte_malloc.h>
#include <rte_mbuf.h>
#include <rte_random.h>
#include <rte_hash_crc.h>

#include <pcap.h>
#include <cstdbool>
#include <unistd.h>

#include <fstream>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <utility>

using json = nlohmann::json;

constexpr const uint16_t DROP = ((uint16_t)-1);
constexpr const uint16_t FLOOD = ((uint16_t)-2);

constexpr const uint16_t CRC_SIZE_BYTES = 4;
constexpr const uint16_t MIN_PKT_SIZE_BYTES = 64; // With CRC
constexpr const uint16_t MAX_PKT_SIZE_BYTES = 1518; // With CRC

constexpr const char* const DEFAULT_SRC_MAC = "90:e2:ba:8e:4f:6c";
constexpr const char* const DEFAULT_DST_MAC = "90:e2:ba:8e:4f:6d";

constexpr const time_ns_t PROFILING_EXPIRATION_TIME_NS = 1'000'000'000LL; // 1 second

#define NF_INFO(text, ...)                                                                                             \
  printf(text "\n", ##__VA_ARGS__);                                                                                    \
  fflush(stdout);

#ifdef ENABLE_LOG
#define NF_DEBUG(text, ...)                                                                                            \
  fprintf(stderr, "DEBUG: " text "\n", ##__VA_ARGS__);                                                                 \
  fflush(stderr);
#else // ENABLE_LOG
#define NF_DEBUG(...)
#endif // ENABLE_LOG



#define PARSE_ERROR(argv, format, ...)                                                                                 \
  nf_config_usage(argv);                                                                                               \
  fprintf(stderr, format, ##__VA_ARGS__);                                                                              \
  exit(EXIT_FAILURE);

#define PARSER_ASSERT(cond, fmt, ...)                                                                                  \
  if (!(cond))                                                                                                         \
    rte_exit(EXIT_FAILURE, fmt, ##__VA_ARGS__);

bool nf_init(void);
int nf_process(uint16_t device, uint8_t *buffer, uint16_t packet_length, time_ns_t now);

uintmax_t nf_util_parse_int(const char *str, const char *name, int base, char next) {
  char *temp;
  intmax_t result = strtoimax(str, &temp, base);

  // There's also a weird failure case with overflows, but let's not care
  if (temp == str || *temp != next) {
    rte_exit(EXIT_FAILURE, "Error while parsing '%s': %s\n", name, str);
  }

  return result;
}

bool nf_parse_etheraddr(const char *str, struct rte_ether_addr *addr) {
  return sscanf(str, "%02hhX:%02hhX:%02hhX:%02hhX:%02hhX:%02hhX", addr->addr_bytes + 0, addr->addr_bytes + 1,
                addr->addr_bytes + 2, addr->addr_bytes + 3, addr->addr_bytes + 4, addr->addr_bytes + 5) == 6;
}

struct pkt_t {
  uint8_t data[MAX_PKT_SIZE_BYTES];
  uint32_t len;
  time_ns_t ts;
};

struct dev_pcap_t {
  uint16_t device;
  std::filesystem::path pcap;
  bool warmup;
};

struct config_t {
  std::filesystem::path report_fname;
  std::vector<dev_pcap_t> pcaps;
} config;

struct pcap_data_t {
  const uint8_t *data;
  const struct pcap_pkthdr *header;
};

struct next_packet_t {
  uint16_t device;
  pkt_t pkt;
};

struct pcap_info_t {
  pcap_t* pcap;
  bool assume_ip;
  long start_offset;
  uint64_t total_packets;
  uint64_t total_bytes;
  pkt_t first_packet;
  std::unordered_set<uint16_t> devices;
};

class PcapReader {
private:
  std::unordered_map<std::string, pcap_t*> fname_to_pcap;
  std::unordered_map<pcap_t*, pcap_info_t> pcap_infos;
  std::map<pcap_t *, pkt_t> pending_pkts_per_pcap;
  int64_t last_ts;
  
  // Meta
  uint64_t total_packets;
  uint64_t total_bytes;
  uint64_t processed_packets;
  uint64_t processed_bytes;
  int last_percentage_report;

public:
  PcapReader() {}

  uint64_t get_processed_packets() { return processed_packets; }
  uint64_t get_processed_bytes() { return processed_bytes; }

  void setup(const std::vector<dev_pcap_t> &_pcaps) {
    last_ts                = -1;
    total_packets          = 0;
    total_bytes            = 0;
    processed_packets      = 0;
    last_percentage_report = -1;

    for (const auto &dev_pcap : _pcaps) {
      auto fname_to_pcap_it = fname_to_pcap.find(dev_pcap.pcap.string());
      if (fname_to_pcap_it != fname_to_pcap.end()) {
        pcap_t* pcap = fname_to_pcap_it->second;
        pcap_infos[pcap].devices.insert(dev_pcap.device);
        continue;
      }

      char errbuf[PCAP_ERRBUF_SIZE];
      pcap_t* pcap = pcap_open_offline(dev_pcap.pcap.c_str(), errbuf);

      fname_to_pcap[dev_pcap.pcap.string()] = pcap;
      pcap_infos[pcap] = pcap_info_t();

      pcap_info_t &pcap_info = pcap_infos.at(pcap);

      pcap_info.pcap = pcap;
      pcap_info.devices.insert(dev_pcap.device);

      if (pcap_info.pcap == NULL) {
        rte_exit(EXIT_FAILURE, "pcap_open_offline() failed: %s\n", errbuf);
      }

      int link_hdr_type = pcap_datalink(pcap_info.pcap);

      switch (link_hdr_type) {
      case DLT_EN10MB:
        // Normal ethernet, as expected.
        pcap_info.assume_ip = false;
        break;
      case DLT_RAW:
        // Contains raw IP packets.
        pcap_info.assume_ip = true;
        break;
      default: {
        fprintf(stderr, "Unknown header type (%d)", link_hdr_type);
        exit(1);
      }
      }

      FILE *pcap_fptr = pcap_file(pcap_info.pcap);
      assert(pcap_fptr && "Invalid pcap file pointer");
      pcap_info.start_offset = ftell(pcap_fptr);

      pcap_info.total_packets = 0;
      pcap_info.total_bytes   = 0;

      pkt_t pkt;
      while (read(pcap_info.pcap, pkt)) {
        if (pcap_info.total_packets == 0) {
          pcap_info.first_packet = pkt;
        }

        pcap_info.total_packets++;
        pcap_info.total_bytes += pkt.len + CRC_SIZE_BYTES;
      }
      
      total_packets += pcap_info.total_packets;
      total_bytes += pcap_info.total_bytes;

      pending_pkts_per_pcap[pcap_info.pcap] = pcap_info.first_packet;
    }
  }

  std::vector<next_packet_t> get_next_packets() {
    int64_t ts = -1;
    for (const auto& [pending_pcap, pending_pkt] : pending_pkts_per_pcap) {
      if (ts == -1 || pending_pkt.ts < ts) {
        ts = pending_pkt.ts;
      }
    }

    if (ts == -1) {
      return {};
    }

    pcap_t* chosen_pcap = nullptr;
    std::vector<next_packet_t> next_packets;
    for (const auto& [pending_pcap, pending_pkt] : pending_pkts_per_pcap) {
      if (pending_pkt.ts != ts) {
        continue;
      }

      for (uint16_t dev : pcap_infos[pending_pcap].devices) {
        next_packet_t next_pkt = {
          .device = dev,
          .pkt = pending_pkt
        };
        next_packets.push_back(next_pkt);

        processed_packets += 1;
        processed_bytes += pending_pkt.len + CRC_SIZE_BYTES;
      }

      chosen_pcap = pending_pcap;
      break;
    }

    last_ts = ts;

    show_progress();

    pkt_t new_pkt;
    if (read(chosen_pcap, new_pkt)) {
      pending_pkts_per_pcap[chosen_pcap] = new_pkt;
    } else {
      pending_pkts_per_pcap.erase(chosen_pcap);
    }

    return next_packets;
  }

private:
  bool read(pcap_t* pcap, pkt_t &pkt) {
    const uint8_t *data;
    struct pcap_pkthdr *hdr;

    if (pcap_next_ex(pcap, &hdr, &data) != 1) {
      rewind(pcap);
      return false;
    }

    uint8_t *pkt_data = pkt.data;

    pkt.len = hdr->len;

    if (pcap_infos.at(pcap).assume_ip) {
      struct rte_ether_hdr *eth_hdr = (struct rte_ether_hdr *)pkt_data;
      nf_parse_etheraddr(DEFAULT_DST_MAC, &eth_hdr->dst_addr);
      nf_parse_etheraddr(DEFAULT_SRC_MAC, &eth_hdr->src_addr);
      eth_hdr->ether_type = rte_bswap16(RTE_ETHER_TYPE_IPV4);
      pkt_data += sizeof(struct rte_ether_hdr);
      pkt.len += sizeof(struct rte_ether_hdr);
    }

    memcpy(pkt_data, data, hdr->caplen);
    pkt.ts  = hdr->ts.tv_sec * 1e9 + hdr->ts.tv_usec * 1e3;

    return true;
  }

  // WARNING: this does not work on windows!
  // https://winpcap-users.winpcap.narkive.com/scCKD3x2/packet-random-access-using-file-seek
  void rewind(pcap_t* pcap) {
    long pcap_start = pcap_infos.at(pcap).start_offset;
    FILE *pcap_fptr = pcap_file(pcap);
    fseek(pcap_fptr, pcap_start, SEEK_SET);
  }

  void show_progress() {
    int progress = 100.0 * processed_packets / total_packets;

    if (progress <= last_percentage_report) {
      return;
    }

    last_percentage_report = progress;
    printf("\r[Progress %3d%%]", progress);
    if (progress == 100)
      printf("\n");
    fflush(stdout);
  }
};

void nf_log_pkt(time_ns_t time, uint16_t device, uint8_t *packet, uint16_t packet_length) {
  struct rte_ether_hdr *rte_ether_header = (struct rte_ether_hdr *)(packet);
  struct rte_ipv4_hdr *rte_ipv4_header   = (struct rte_ipv4_hdr *)(packet + sizeof(struct rte_ether_hdr));
  struct tcpudp_hdr *tcpudp_header =
      (struct tcpudp_hdr *)(packet + sizeof(struct rte_ether_hdr) + sizeof(struct rte_ipv4_hdr));

  NF_DEBUG("[%lu:%u] %u.%u.%u.%u:%u -> %u.%u.%u.%u:%u", time, device, (rte_ipv4_header->src_addr >> 0) & 0xff,
           (rte_ipv4_header->src_addr >> 8) & 0xff, (rte_ipv4_header->src_addr >> 16) & 0xff,
           (rte_ipv4_header->src_addr >> 24) & 0xff, rte_bswap16(tcpudp_header->src_port),
           (rte_ipv4_header->dst_addr >> 0) & 0xff, (rte_ipv4_header->dst_addr >> 8) & 0xff,
           (rte_ipv4_header->dst_addr >> 16) & 0xff, (rte_ipv4_header->dst_addr >> 24) & 0xff,
           rte_bswap16(tcpudp_header->dst_port));
}

void nf_config_usage(char **argv) {
  NF_INFO("Usage: %s <JSON output filename> [[--warmup] dev0:pcap0] "
          "[[--warmup] dev1:pcap1] ...\n",
          argv[0]);
}

void nf_config_print(void) {
  NF_INFO("----- Config -----");
  NF_INFO("report: %s", config.report_fname.c_str());
  for (const auto &dev_pcap : config.pcaps) {
    NF_INFO("device: %u | pcap: %s | warmup: %s", dev_pcap.device, dev_pcap.pcap.filename().c_str(),
            dev_pcap.warmup ? "yes" : "no");
  }
  NF_INFO("--- ---------- ---");
}

void nf_config_init(int argc, char **argv) {
  if (argc < 3) {
    PARSE_ERROR(argv, "Insufficient arguments.\n");
  }

  config.report_fname = argv[1];

  bool incoming_warmup = false;

  // split the arguments into device and pcap pairs joined by a :
  for (int i = 2; i < argc; i++) {
    char *arg = argv[i];

    if (strcmp(arg, "--warmup") == 0) {
      incoming_warmup = true;
      continue;
    }

    char *device_str = strtok(arg, ":");
    char *pcap_str   = strtok(NULL, ":");

    if (!device_str || !pcap_str) {
      PARSE_ERROR(argv, "Invalid argument format: %s\n", arg);
    }

    dev_pcap_t dev_pcap;
    dev_pcap.device = nf_util_parse_int(device_str, "device", 10, '\0');
    dev_pcap.pcap   = pcap_str;
    dev_pcap.warmup = incoming_warmup;

    config.pcaps.push_back(dev_pcap);

    incoming_warmup = false;
  }

  nf_config_print();
}

bool warmup;

int profiler_expire_items_single_map(struct DoubleChain *dchain, struct Vector *vector, struct Map *map, time_ns_t time)  {
  if (!warmup)
    return expire_items_single_map(dchain, vector, map, time - PROFILING_EXPIRATION_TIME_NS);
  return 0;
}

struct Stats {
  struct key_t {
    uint8_t *data;
    uint32_t len;

    key_t(const uint8_t *_data, uint32_t _len) : len(_len) {
      data = new uint8_t[len];
      memcpy(data, _data, len);
    }

    key_t(const key_t &other) : len(other.len) {
      data = new uint8_t[len];
      memcpy(data, other.data, len);
    }

    bool operator==(const key_t &other) const { return len == other.len && memcmp(data, other.data, len) == 0; }

    ~key_t() { delete[] data; }
  };

  struct KeyHasher {
    std::size_t operator()(const key_t &key) const { return hash_obj((void *)key.data, key.len); }
  };

  std::unordered_map<key_t, uint64_t, KeyHasher> key_counter;
  std::unordered_map<uint32_t, std::unordered_set<uint32_t>> mask_to_crc32;
  uint64_t total_count;

  Stats() : total_count(0) {
    uint32_t mask = 0;
    while (1) {
      mask                = (mask << 1) | 1;
      mask_to_crc32[mask] = {};
      if (mask == 0xffffffff) {
        break;
      }
    }
  }

  void update(const void *key, uint32_t len) {
    key_t k((uint8_t *)key, len);
    key_counter[k]++;
    total_count++;

    uint32_t crc32 = rte_hash_crc(k.data, k.len, 0xffffffff);
    for (auto &[mask, hashes] : mask_to_crc32) {
      hashes.insert(crc32 & mask);
    }
  }
};

struct MapStats {
  struct epoch_t {
    Stats stats;
    time_ns_t start;
    time_ns_t end;
    bool warmup;

    epoch_t(time_ns_t _start, bool _warmup) : start(_start), end(-1), warmup(_warmup) {}
  };

  std::unordered_map<int, Stats> stats_per_node;
  std::vector<epoch_t> epochs;
  time_ns_t epoch_duration;

  MapStats() : epoch_duration(PROFILING_EXPIRATION_TIME_NS) {}

  void init(int op) { stats_per_node.insert({op, Stats()}); }

  void update(int op, const void *key, uint32_t len, time_ns_t now) {
    if (epochs.empty() || (epochs.back().warmup && !warmup) || now - epochs.back().start > epoch_duration) {
      epochs.emplace_back(now, warmup);
    }

    stats_per_node.at(op).update(key, len);
    epochs.back().stats.update(key, len);
    epochs.back().end = now;
  }
};

std::vector<uint16_t> ports;

struct PortStats {
  std::unordered_map<uint16_t, uint64_t> counters_per_port;
  uint64_t drop_counter;
  uint64_t flood_counter;

  PortStats() : drop_counter(0), flood_counter(0) {
    for (uint16_t port : ports) {
      counters_per_port[port] = 0;
    }
  }

  void inc_fwd(uint16_t port) {
    if (!warmup) {
      auto found_it = counters_per_port.find(port);
      if (found_it == counters_per_port.end()) {
        counters_per_port[port] = 1;
      } else {
        found_it->second++;
      }
    }
  }

  void inc_drop() {
    if (!warmup) {
      drop_counter++;
    }
  }

  void inc_flood() {
    if (!warmup) {
      flood_counter++;
    }
  }
};

struct expiration_tracker_t {
  struct epoch_t {
    time_ns_t start;
    time_ns_t end;
    bool warmup;
    uint64_t expirations;
  
    epoch_t(time_ns_t _start, bool _warmup) : start(_start), end(-1), warmup(_warmup), expirations(0) {}
  };

  std::vector<epoch_t> epochs;

  void update(uint64_t expirations, time_ns_t now) {
    if (epochs.empty() || (epochs.back().warmup && !warmup) || now - epochs.back().start > PROFILING_EXPIRATION_TIME_NS) {
      epochs.emplace_back(now, warmup);
    }

    if (!warmup) {
      epochs.back().expirations += expirations;
    }

    if (!epochs.empty()) {
      epochs.back().end = now;
    }
  }
};

struct LnStats {
  std::set<std::pair<uint32_t, uint32_t>> inputs; // distinct (x, scale) pairs

  void update(uint32_t x, uint32_t scale) {
    if (!warmup) {
      inputs.insert({x, scale});
    }
  }
};

PcapReader warmup_reader;
PcapReader reader;
std::unordered_map<uint64_t, MapStats> stats_per_map;
std::unordered_map<int, PortStats> forwarding_stats_per_route_op;
std::unordered_map<uint64_t, uint64_t> node_pkt_counter;
std::unordered_map<int, LnStats> ln_stats_per_node;
time_ns_t elapsed_time;
expiration_tracker_t expiration_tracker;

void inc_path_counter(int i) {
  if (warmup) {
    return;
  }

  node_pkt_counter[i]++;
}

void generate_report() {
  json report;

  report["config"]          = json::object();
  report["config"]["pcaps"] = json::array();
  for (const auto &dev_pcap : config.pcaps) {
    json dev_pcap_elem;
    dev_pcap_elem["device"] = dev_pcap.device;
    dev_pcap_elem["pcap"]   = dev_pcap.pcap.filename().stem().string();
    dev_pcap_elem["warmup"] = dev_pcap.warmup;
    report["config"]["pcaps"].push_back(dev_pcap_elem);
  }

  report["forwarding_stats"] = json::object();
  for (const auto&[route_op, port_stats] : forwarding_stats_per_route_op) {
    report["forwarding_stats"][std::to_string(route_op)] = json::object();
    report["forwarding_stats"][std::to_string(route_op)]["drop"]  = port_stats.drop_counter;
    report["forwarding_stats"][std::to_string(route_op)]["flood"] = port_stats.flood_counter;
    report["forwarding_stats"][std::to_string(route_op)]["ports"] = json::object();
    for (const auto&[port, count] : port_stats.counters_per_port) {
      report["forwarding_stats"][std::to_string(route_op)]["ports"][std::to_string(port)] = count;
    }
  }

  report["counters"] = json::object();
  for (const auto& [node_id, count] : node_pkt_counter) {
    report["counters"][std::to_string(node_id)] = count;
  }

  report["ln_inputs"] = json::object();
  for (const auto &[node_id, ln_stats] : ln_stats_per_node) {
    json entries = json::array();
    for (const auto &[x, scale] : ln_stats.inputs) {
      json entry;
      entry["x"]     = x;
      entry["scale"] = scale;
      entries.push_back(entry);
    }
    report["ln_inputs"][std::to_string(node_id)] = entries;
  }

  report["meta"]            = json::object();
  report["meta"]["elapsed"] = elapsed_time;
  report["meta"]["pkts"]    = reader.get_processed_packets();
  report["meta"]["bytes"]   = reader.get_processed_bytes();
  
  report["expirations_per_epoch"] = json::array();
  for (const auto &epoch : expiration_tracker.epochs) {
    report["expirations_per_epoch"].push_back(epoch.expirations);
  }

  report["stats_per_map"] = json::object();

  for (const auto &[map, map_stats] : stats_per_map) {
    json map_stats_json;

    map_stats_json["nodes"] = json::array();
    for (const auto &[map_op, stats] : map_stats.stats_per_node) {
      json map_op_stats_json;
      map_op_stats_json["node"]          = map_op;
      map_op_stats_json["pkts_per_flow"] = json::array();
      map_op_stats_json["flows"]         = stats.key_counter.size();

      map_op_stats_json["crc32_hashes_per_mask"] = json::object();
      for (const auto &[mask, crc32_hashes] : stats.mask_to_crc32) {
        map_op_stats_json["crc32_hashes_per_mask"][std::to_string(mask)] = crc32_hashes.size();
      }

      auto build_pkts_per_flow = [&stats] {
        auto pkts_per_flow = json::array();
        std::vector<uint64_t> ppf;
        for (const auto &map_key_stats : stats.key_counter) {
          ppf.push_back(map_key_stats.second);
        }
        std::sort(ppf.begin(), ppf.end(), std::greater<>());
        for (uint64_t packets : ppf) {
          pkts_per_flow.push_back(packets);
        }
        return pkts_per_flow;
      };

      map_op_stats_json["pkts_per_flow"] = build_pkts_per_flow();
      map_op_stats_json["pkts"]          = stats.total_count;

      map_stats_json["nodes"].push_back(map_op_stats_json);
    }

    map_stats_json["epochs"] = json::array();
    for (size_t i = 0; i < map_stats.epochs.size(); i++) {
      const auto &epoch = map_stats.epochs[i];

      json epoch_json;
      epoch_json["dt_ns"]                    = epoch.end - epoch.start;
      epoch_json["warmup"]                   = epoch.warmup;
      epoch_json["pkts"]                     = epoch.stats.total_count;
      epoch_json["flows"]                    = epoch.stats.key_counter.size();
      epoch_json["pkts_per_persistent_flow"] = json::array();
      epoch_json["pkts_per_new_flow"]        = json::array();

      std::vector<uint64_t> pf;
      std::vector<uint64_t> nf;
      for (const auto &[key, pkts] : epoch.stats.key_counter) {
        if (i == 0 ||
            (map_stats.epochs[i - 1].stats.key_counter.find(key) == map_stats.epochs[i - 1].stats.key_counter.end())) {
          nf.push_back(pkts);
        } else {
          pf.push_back(pkts);
        }
      }
      std::sort(pf.begin(), pf.end(), std::greater<>());
      std::sort(nf.begin(), nf.end(), std::greater<>());

      for (uint64_t packets : pf) {
        epoch_json["pkts_per_persistent_flow"].push_back(packets);
      }

      for (uint64_t packets : nf) {
        epoch_json["pkts_per_new_flow"].push_back(packets);
      }

      map_stats_json["epochs"].push_back(epoch_json);
    }

    report["stats_per_map"][std::to_string(map)] = map_stats_json;
  }

  if (config.report_fname.has_parent_path() && !std::filesystem::exists(config.report_fname.parent_path())) {
    std::filesystem::create_directories(config.report_fname.parent_path());
  }

  std::ofstream os = std::ofstream(config.report_fname);
  os << report.dump(2);
  os.flush();
  os.close();

  NF_INFO("Generated report %s", config.report_fname.c_str());
}

// Main worker method (for now used on a single thread...)
static void worker_main() {
  if (!nf_init()) {
    rte_exit(EXIT_FAILURE, "Error initializing NF");
  }

  std::vector<dev_pcap_t> warmup_pcaps;
  std::vector<dev_pcap_t> pcaps;

  for (const auto &dev_pcap : config.pcaps) {
    if (dev_pcap.warmup) {
      warmup_pcaps.push_back(dev_pcap);
    } else {
      pcaps.push_back(dev_pcap);
    }
  }

  puts("Setting up pcap readers...");

  warmup_reader.setup(warmup_pcaps);
  reader.setup(pcaps);

  puts("Processing warmup packets...");

  // First process warmup packets
  warmup = true;
  std::vector<next_packet_t> next_pkts;
  while (!(next_pkts = warmup_reader.get_next_packets()).empty()) {
    for (next_packet_t& next_pkt : next_pkts) {
      nf_process(next_pkt.device, next_pkt.pkt.data, next_pkt.pkt.len, next_pkt.pkt.ts);
    }
  }
  warmup = false;

  puts("Processing NF packets...");

  // Generate the first packet manually to record the starting time
  next_pkts = reader.get_next_packets();
  assert(!next_pkts.empty() && "Failed to generate the first packet");

  time_ns_t first_pkt_time = next_pkts.front().pkt.ts;
  time_ns_t start_time = first_pkt_time;
  time_ns_t last_time  = first_pkt_time;

  while (!next_pkts.empty()) {
    // Ignore destination device, we don't forward anywhere
    for (next_packet_t& next_pkt : next_pkts) {
      nf_process(next_pkt.device, next_pkt.pkt.data, next_pkt.pkt.len, next_pkt.pkt.ts);
    }
    
    elapsed_time += next_pkts.back().pkt.ts - last_time;
    last_time = next_pkts.back().pkt.ts;

    next_pkts = reader.get_next_packets();
  }

  NF_INFO("Elapsed virtual time: %lf s", (double)elapsed_time / 1e9);
}

int main(int argc, char **argv) {
  nf_config_init(argc, argv);
  worker_main();
  generate_report();
  return 0;
}

struct Vector *vector;
struct Vector *vector2;
struct Vector *vector3;
struct Vector *vector4;
struct Vector *vector5;
struct Vector *vector6;
struct LPM *lpm;
struct LPM *lpm2;


bool nf_init() {
  int vector_alloc_success = vector_allocate(8, 65536, &vector);
  if (!vector_alloc_success) {
    return false;
  }
  int vector_alloc_success2 = vector_allocate(4, 65536, &vector2);
  if (!vector_alloc_success2) {
    return false;
  }
  int vector_alloc_success3 = vector_allocate(4, 65536, &vector3);
  if (!vector_alloc_success3) {
    return false;
  }
  int vector_alloc_success4 = vector_allocate(4, 65536, &vector4);
  if (!vector_alloc_success4) {
    return false;
  }
  int vector_alloc_success5 = vector_allocate(4, 65536, &vector5);
  if (!vector_alloc_success5) {
    return false;
  }
  int vector_alloc_success6 = vector_allocate(4, 65536, &vector6);
  if (!vector_alloc_success6) {
    return false;
  }
  int lpm_alloc_success = lpm_allocate(28, 9, &lpm);
  if (!lpm_alloc_success) {
    return false;
  }
  int lpm_alloc_success2 = lpm_allocate(28, 9, &lpm2);
  if (!lpm_alloc_success2) {
    return false;
  }
  uint8_t lpm_prefix[9];
  lpm_prefix[0] = 6;
  lpm_prefix[1] = 0;
  lpm_prefix[2] = 0;
  lpm_prefix[3] = 0;
  lpm_prefix[4] = 1;
  lpm_prefix[5] = 0;
  lpm_prefix[6] = 0;
  lpm_prefix[7] = 0;
  lpm_prefix[8] = 0;
  int lpm_update_elem_success = lpm_update(lpm, lpm_prefix, 57, 1);
  if (!lpm_update_elem_success) {
    return false;
  }
  uint8_t lpm_prefix2[9];
  lpm_prefix2[0] = 6;
  lpm_prefix2[1] = 0;
  lpm_prefix2[2] = 0;
  lpm_prefix2[3] = 0;
  lpm_prefix2[4] = 1;
  lpm_prefix2[5] = 0;
  lpm_prefix2[6] = 0;
  lpm_prefix2[7] = 0;
  lpm_prefix2[8] = 0;
  int lpm_update_elem_success2 = lpm_update(lpm2, lpm_prefix2, 57, 1);
  if (!lpm_update_elem_success2) {
    return false;
  }
  uint8_t lpm_prefix3[9];
  lpm_prefix3[0] = 6;
  lpm_prefix3[1] = 0;
  lpm_prefix3[2] = 0;
  lpm_prefix3[3] = 0;
  lpm_prefix3[4] = 2;
  lpm_prefix3[5] = 0;
  lpm_prefix3[6] = 0;
  lpm_prefix3[7] = 0;
  lpm_prefix3[8] = 0;
  int lpm_update_elem_success3 = lpm_update(lpm, lpm_prefix3, 57, 1);
  if (!lpm_update_elem_success3) {
    return false;
  }
  uint8_t lpm_prefix4[9];
  lpm_prefix4[0] = 6;
  lpm_prefix4[1] = 0;
  lpm_prefix4[2] = 0;
  lpm_prefix4[3] = 0;
  lpm_prefix4[4] = 2;
  lpm_prefix4[5] = 0;
  lpm_prefix4[6] = 0;
  lpm_prefix4[7] = 0;
  lpm_prefix4[8] = 0;
  int lpm_update_elem_success4 = lpm_update(lpm2, lpm_prefix4, 57, 1);
  if (!lpm_update_elem_success4) {
    return false;
  }
  uint8_t lpm_prefix5[9];
  lpm_prefix5[0] = 6;
  lpm_prefix5[1] = 0;
  lpm_prefix5[2] = 0;
  lpm_prefix5[3] = 0;
  lpm_prefix5[4] = 3;
  lpm_prefix5[5] = 0;
  lpm_prefix5[6] = 0;
  lpm_prefix5[7] = 0;
  lpm_prefix5[8] = 0;
  int lpm_update_elem_success5 = lpm_update(lpm, lpm_prefix5, 57, 1);
  if (!lpm_update_elem_success5) {
    return false;
  }
  uint8_t lpm_prefix6[9];
  lpm_prefix6[0] = 6;
  lpm_prefix6[1] = 0;
  lpm_prefix6[2] = 0;
  lpm_prefix6[3] = 0;
  lpm_prefix6[4] = 3;
  lpm_prefix6[5] = 0;
  lpm_prefix6[6] = 0;
  lpm_prefix6[7] = 0;
  lpm_prefix6[8] = 0;
  int lpm_update_elem_success6 = lpm_update(lpm2, lpm_prefix6, 57, 1);
  if (!lpm_update_elem_success6) {
    return false;
  }
  uint8_t lpm_prefix7[9];
  lpm_prefix7[0] = 6;
  lpm_prefix7[1] = 0;
  lpm_prefix7[2] = 0;
  lpm_prefix7[3] = 0;
  lpm_prefix7[4] = 4;
  lpm_prefix7[5] = 0;
  lpm_prefix7[6] = 0;
  lpm_prefix7[7] = 0;
  lpm_prefix7[8] = 0;
  int lpm_update_elem_success7 = lpm_update(lpm, lpm_prefix7, 57, 1);
  if (!lpm_update_elem_success7) {
    return false;
  }
  uint8_t lpm_prefix8[9];
  lpm_prefix8[0] = 6;
  lpm_prefix8[1] = 0;
  lpm_prefix8[2] = 0;
  lpm_prefix8[3] = 0;
  lpm_prefix8[4] = 4;
  lpm_prefix8[5] = 0;
  lpm_prefix8[6] = 0;
  lpm_prefix8[7] = 0;
  lpm_prefix8[8] = 0;
  int lpm_update_elem_success8 = lpm_update(lpm2, lpm_prefix8, 57, 1);
  if (!lpm_update_elem_success8) {
    return false;
  }
  uint8_t lpm_prefix9[9];
  lpm_prefix9[0] = 6;
  lpm_prefix9[1] = 0;
  lpm_prefix9[2] = 0;
  lpm_prefix9[3] = 0;
  lpm_prefix9[4] = 5;
  lpm_prefix9[5] = 0;
  lpm_prefix9[6] = 0;
  lpm_prefix9[7] = 0;
  lpm_prefix9[8] = 0;
  int lpm_update_elem_success9 = lpm_update(lpm, lpm_prefix9, 57, 1);
  if (!lpm_update_elem_success9) {
    return false;
  }
  uint8_t lpm_prefix10[9];
  lpm_prefix10[0] = 6;
  lpm_prefix10[1] = 0;
  lpm_prefix10[2] = 0;
  lpm_prefix10[3] = 0;
  lpm_prefix10[4] = 5;
  lpm_prefix10[5] = 0;
  lpm_prefix10[6] = 0;
  lpm_prefix10[7] = 0;
  lpm_prefix10[8] = 0;
  int lpm_update_elem_success10 = lpm_update(lpm2, lpm_prefix10, 57, 1);
  if (!lpm_update_elem_success10) {
    return false;
  }
  uint8_t lpm_prefix11[9];
  lpm_prefix11[0] = 6;
  lpm_prefix11[1] = 0;
  lpm_prefix11[2] = 0;
  lpm_prefix11[3] = 0;
  lpm_prefix11[4] = 6;
  lpm_prefix11[5] = 0;
  lpm_prefix11[6] = 0;
  lpm_prefix11[7] = 0;
  lpm_prefix11[8] = 0;
  int lpm_update_elem_success11 = lpm_update(lpm, lpm_prefix11, 57, 1);
  if (!lpm_update_elem_success11) {
    return false;
  }
  uint8_t lpm_prefix12[9];
  lpm_prefix12[0] = 6;
  lpm_prefix12[1] = 0;
  lpm_prefix12[2] = 0;
  lpm_prefix12[3] = 0;
  lpm_prefix12[4] = 6;
  lpm_prefix12[5] = 0;
  lpm_prefix12[6] = 0;
  lpm_prefix12[7] = 0;
  lpm_prefix12[8] = 0;
  int lpm_update_elem_success12 = lpm_update(lpm2, lpm_prefix12, 57, 1);
  if (!lpm_update_elem_success12) {
    return false;
  }
  uint8_t lpm_prefix13[9];
  lpm_prefix13[0] = 6;
  lpm_prefix13[1] = 0;
  lpm_prefix13[2] = 0;
  lpm_prefix13[3] = 0;
  lpm_prefix13[4] = 7;
  lpm_prefix13[5] = 0;
  lpm_prefix13[6] = 0;
  lpm_prefix13[7] = 0;
  lpm_prefix13[8] = 0;
  int lpm_update_elem_success13 = lpm_update(lpm, lpm_prefix13, 57, 1);
  if (!lpm_update_elem_success13) {
    return false;
  }
  uint8_t lpm_prefix14[9];
  lpm_prefix14[0] = 6;
  lpm_prefix14[1] = 0;
  lpm_prefix14[2] = 0;
  lpm_prefix14[3] = 0;
  lpm_prefix14[4] = 7;
  lpm_prefix14[5] = 0;
  lpm_prefix14[6] = 0;
  lpm_prefix14[7] = 0;
  lpm_prefix14[8] = 0;
  int lpm_update_elem_success14 = lpm_update(lpm2, lpm_prefix14, 57, 1);
  if (!lpm_update_elem_success14) {
    return false;
  }
  uint8_t lpm_prefix15[9];
  lpm_prefix15[0] = 6;
  lpm_prefix15[1] = 0;
  lpm_prefix15[2] = 0;
  lpm_prefix15[3] = 0;
  lpm_prefix15[4] = 8;
  lpm_prefix15[5] = 0;
  lpm_prefix15[6] = 0;
  lpm_prefix15[7] = 0;
  lpm_prefix15[8] = 0;
  int lpm_update_elem_success15 = lpm_update(lpm, lpm_prefix15, 57, 1);
  if (!lpm_update_elem_success15) {
    return false;
  }
  uint8_t lpm_prefix16[9];
  lpm_prefix16[0] = 6;
  lpm_prefix16[1] = 0;
  lpm_prefix16[2] = 0;
  lpm_prefix16[3] = 0;
  lpm_prefix16[4] = 8;
  lpm_prefix16[5] = 0;
  lpm_prefix16[6] = 0;
  lpm_prefix16[7] = 0;
  lpm_prefix16[8] = 0;
  int lpm_update_elem_success16 = lpm_update(lpm2, lpm_prefix16, 57, 1);
  if (!lpm_update_elem_success16) {
    return false;
  }
  uint8_t lpm_prefix17[9];
  lpm_prefix17[0] = 6;
  lpm_prefix17[1] = 0;
  lpm_prefix17[2] = 0;
  lpm_prefix17[3] = 0;
  lpm_prefix17[4] = 9;
  lpm_prefix17[5] = 0;
  lpm_prefix17[6] = 0;
  lpm_prefix17[7] = 0;
  lpm_prefix17[8] = 0;
  int lpm_update_elem_success17 = lpm_update(lpm, lpm_prefix17, 57, 1);
  if (!lpm_update_elem_success17) {
    return false;
  }
  uint8_t lpm_prefix18[9];
  lpm_prefix18[0] = 6;
  lpm_prefix18[1] = 0;
  lpm_prefix18[2] = 0;
  lpm_prefix18[3] = 0;
  lpm_prefix18[4] = 9;
  lpm_prefix18[5] = 0;
  lpm_prefix18[6] = 0;
  lpm_prefix18[7] = 0;
  lpm_prefix18[8] = 0;
  int lpm_update_elem_success18 = lpm_update(lpm2, lpm_prefix18, 57, 1);
  if (!lpm_update_elem_success18) {
    return false;
  }
  uint8_t lpm_prefix19[9];
  lpm_prefix19[0] = 6;
  lpm_prefix19[1] = 0;
  lpm_prefix19[2] = 0;
  lpm_prefix19[3] = 0;
  lpm_prefix19[4] = 10;
  lpm_prefix19[5] = 0;
  lpm_prefix19[6] = 0;
  lpm_prefix19[7] = 0;
  lpm_prefix19[8] = 0;
  int lpm_update_elem_success19 = lpm_update(lpm, lpm_prefix19, 57, 1);
  if (!lpm_update_elem_success19) {
    return false;
  }
  uint8_t lpm_prefix20[9];
  lpm_prefix20[0] = 6;
  lpm_prefix20[1] = 0;
  lpm_prefix20[2] = 0;
  lpm_prefix20[3] = 0;
  lpm_prefix20[4] = 10;
  lpm_prefix20[5] = 0;
  lpm_prefix20[6] = 0;
  lpm_prefix20[7] = 0;
  lpm_prefix20[8] = 0;
  int lpm_update_elem_success20 = lpm_update(lpm2, lpm_prefix20, 57, 1);
  if (!lpm_update_elem_success20) {
    return false;
  }
  uint8_t lpm_prefix21[9];
  lpm_prefix21[0] = 6;
  lpm_prefix21[1] = 0;
  lpm_prefix21[2] = 0;
  lpm_prefix21[3] = 0;
  lpm_prefix21[4] = 11;
  lpm_prefix21[5] = 0;
  lpm_prefix21[6] = 0;
  lpm_prefix21[7] = 0;
  lpm_prefix21[8] = 0;
  int lpm_update_elem_success21 = lpm_update(lpm, lpm_prefix21, 57, 1);
  if (!lpm_update_elem_success21) {
    return false;
  }
  uint8_t lpm_prefix22[9];
  lpm_prefix22[0] = 6;
  lpm_prefix22[1] = 0;
  lpm_prefix22[2] = 0;
  lpm_prefix22[3] = 0;
  lpm_prefix22[4] = 11;
  lpm_prefix22[5] = 0;
  lpm_prefix22[6] = 0;
  lpm_prefix22[7] = 0;
  lpm_prefix22[8] = 0;
  int lpm_update_elem_success22 = lpm_update(lpm2, lpm_prefix22, 57, 1);
  if (!lpm_update_elem_success22) {
    return false;
  }
  uint8_t lpm_prefix23[9];
  lpm_prefix23[0] = 6;
  lpm_prefix23[1] = 0;
  lpm_prefix23[2] = 0;
  lpm_prefix23[3] = 0;
  lpm_prefix23[4] = 12;
  lpm_prefix23[5] = 0;
  lpm_prefix23[6] = 0;
  lpm_prefix23[7] = 0;
  lpm_prefix23[8] = 0;
  int lpm_update_elem_success23 = lpm_update(lpm, lpm_prefix23, 57, 1);
  if (!lpm_update_elem_success23) {
    return false;
  }
  uint8_t lpm_prefix24[9];
  lpm_prefix24[0] = 6;
  lpm_prefix24[1] = 0;
  lpm_prefix24[2] = 0;
  lpm_prefix24[3] = 0;
  lpm_prefix24[4] = 12;
  lpm_prefix24[5] = 0;
  lpm_prefix24[6] = 0;
  lpm_prefix24[7] = 0;
  lpm_prefix24[8] = 0;
  int lpm_update_elem_success24 = lpm_update(lpm2, lpm_prefix24, 57, 1);
  if (!lpm_update_elem_success24) {
    return false;
  }
  uint8_t lpm_prefix25[9];
  lpm_prefix25[0] = 6;
  lpm_prefix25[1] = 0;
  lpm_prefix25[2] = 0;
  lpm_prefix25[3] = 0;
  lpm_prefix25[4] = 13;
  lpm_prefix25[5] = 0;
  lpm_prefix25[6] = 0;
  lpm_prefix25[7] = 0;
  lpm_prefix25[8] = 0;
  int lpm_update_elem_success25 = lpm_update(lpm, lpm_prefix25, 57, 1);
  if (!lpm_update_elem_success25) {
    return false;
  }
  uint8_t lpm_prefix26[9];
  lpm_prefix26[0] = 6;
  lpm_prefix26[1] = 0;
  lpm_prefix26[2] = 0;
  lpm_prefix26[3] = 0;
  lpm_prefix26[4] = 13;
  lpm_prefix26[5] = 0;
  lpm_prefix26[6] = 0;
  lpm_prefix26[7] = 0;
  lpm_prefix26[8] = 0;
  int lpm_update_elem_success26 = lpm_update(lpm2, lpm_prefix26, 57, 1);
  if (!lpm_update_elem_success26) {
    return false;
  }
  uint8_t lpm_prefix27[9];
  lpm_prefix27[0] = 6;
  lpm_prefix27[1] = 0;
  lpm_prefix27[2] = 0;
  lpm_prefix27[3] = 0;
  lpm_prefix27[4] = 14;
  lpm_prefix27[5] = 0;
  lpm_prefix27[6] = 0;
  lpm_prefix27[7] = 0;
  lpm_prefix27[8] = 0;
  int lpm_update_elem_success27 = lpm_update(lpm, lpm_prefix27, 57, 1);
  if (!lpm_update_elem_success27) {
    return false;
  }
  uint8_t lpm_prefix28[9];
  lpm_prefix28[0] = 6;
  lpm_prefix28[1] = 0;
  lpm_prefix28[2] = 0;
  lpm_prefix28[3] = 0;
  lpm_prefix28[4] = 14;
  lpm_prefix28[5] = 0;
  lpm_prefix28[6] = 0;
  lpm_prefix28[7] = 0;
  lpm_prefix28[8] = 0;
  int lpm_update_elem_success28 = lpm_update(lpm2, lpm_prefix28, 57, 1);
  if (!lpm_update_elem_success28) {
    return false;
  }
  uint8_t lpm_prefix29[9];
  lpm_prefix29[0] = 17;
  lpm_prefix29[1] = 0;
  lpm_prefix29[2] = 0;
  lpm_prefix29[3] = 0;
  lpm_prefix29[4] = 1;
  lpm_prefix29[5] = 0;
  lpm_prefix29[6] = 0;
  lpm_prefix29[7] = 0;
  lpm_prefix29[8] = 0;
  int lpm_update_elem_success29 = lpm_update(lpm, lpm_prefix29, 57, 1);
  if (!lpm_update_elem_success29) {
    return false;
  }
  uint8_t lpm_prefix30[9];
  lpm_prefix30[0] = 17;
  lpm_prefix30[1] = 0;
  lpm_prefix30[2] = 0;
  lpm_prefix30[3] = 0;
  lpm_prefix30[4] = 1;
  lpm_prefix30[5] = 0;
  lpm_prefix30[6] = 0;
  lpm_prefix30[7] = 0;
  lpm_prefix30[8] = 0;
  int lpm_update_elem_success30 = lpm_update(lpm2, lpm_prefix30, 57, 1);
  if (!lpm_update_elem_success30) {
    return false;
  }
  uint8_t lpm_prefix31[9];
  lpm_prefix31[0] = 17;
  lpm_prefix31[1] = 0;
  lpm_prefix31[2] = 0;
  lpm_prefix31[3] = 0;
  lpm_prefix31[4] = 2;
  lpm_prefix31[5] = 0;
  lpm_prefix31[6] = 0;
  lpm_prefix31[7] = 0;
  lpm_prefix31[8] = 0;
  int lpm_update_elem_success31 = lpm_update(lpm, lpm_prefix31, 57, 1);
  if (!lpm_update_elem_success31) {
    return false;
  }
  uint8_t lpm_prefix32[9];
  lpm_prefix32[0] = 17;
  lpm_prefix32[1] = 0;
  lpm_prefix32[2] = 0;
  lpm_prefix32[3] = 0;
  lpm_prefix32[4] = 2;
  lpm_prefix32[5] = 0;
  lpm_prefix32[6] = 0;
  lpm_prefix32[7] = 0;
  lpm_prefix32[8] = 0;
  int lpm_update_elem_success32 = lpm_update(lpm2, lpm_prefix32, 57, 1);
  if (!lpm_update_elem_success32) {
    return false;
  }
  uint8_t lpm_prefix33[9];
  lpm_prefix33[0] = 17;
  lpm_prefix33[1] = 0;
  lpm_prefix33[2] = 0;
  lpm_prefix33[3] = 0;
  lpm_prefix33[4] = 3;
  lpm_prefix33[5] = 0;
  lpm_prefix33[6] = 0;
  lpm_prefix33[7] = 0;
  lpm_prefix33[8] = 0;
  int lpm_update_elem_success33 = lpm_update(lpm, lpm_prefix33, 57, 1);
  if (!lpm_update_elem_success33) {
    return false;
  }
  uint8_t lpm_prefix34[9];
  lpm_prefix34[0] = 17;
  lpm_prefix34[1] = 0;
  lpm_prefix34[2] = 0;
  lpm_prefix34[3] = 0;
  lpm_prefix34[4] = 3;
  lpm_prefix34[5] = 0;
  lpm_prefix34[6] = 0;
  lpm_prefix34[7] = 0;
  lpm_prefix34[8] = 0;
  int lpm_update_elem_success34 = lpm_update(lpm2, lpm_prefix34, 57, 1);
  if (!lpm_update_elem_success34) {
    return false;
  }
  uint8_t lpm_prefix35[9];
  lpm_prefix35[0] = 17;
  lpm_prefix35[1] = 0;
  lpm_prefix35[2] = 0;
  lpm_prefix35[3] = 0;
  lpm_prefix35[4] = 4;
  lpm_prefix35[5] = 0;
  lpm_prefix35[6] = 0;
  lpm_prefix35[7] = 0;
  lpm_prefix35[8] = 0;
  int lpm_update_elem_success35 = lpm_update(lpm, lpm_prefix35, 57, 1);
  if (!lpm_update_elem_success35) {
    return false;
  }
  uint8_t lpm_prefix36[9];
  lpm_prefix36[0] = 17;
  lpm_prefix36[1] = 0;
  lpm_prefix36[2] = 0;
  lpm_prefix36[3] = 0;
  lpm_prefix36[4] = 4;
  lpm_prefix36[5] = 0;
  lpm_prefix36[6] = 0;
  lpm_prefix36[7] = 0;
  lpm_prefix36[8] = 0;
  int lpm_update_elem_success36 = lpm_update(lpm2, lpm_prefix36, 57, 1);
  if (!lpm_update_elem_success36) {
    return false;
  }
  uint8_t lpm_prefix37[9];
  lpm_prefix37[0] = 17;
  lpm_prefix37[1] = 0;
  lpm_prefix37[2] = 0;
  lpm_prefix37[3] = 0;
  lpm_prefix37[4] = 5;
  lpm_prefix37[5] = 0;
  lpm_prefix37[6] = 0;
  lpm_prefix37[7] = 0;
  lpm_prefix37[8] = 0;
  int lpm_update_elem_success37 = lpm_update(lpm, lpm_prefix37, 57, 1);
  if (!lpm_update_elem_success37) {
    return false;
  }
  uint8_t lpm_prefix38[9];
  lpm_prefix38[0] = 17;
  lpm_prefix38[1] = 0;
  lpm_prefix38[2] = 0;
  lpm_prefix38[3] = 0;
  lpm_prefix38[4] = 5;
  lpm_prefix38[5] = 0;
  lpm_prefix38[6] = 0;
  lpm_prefix38[7] = 0;
  lpm_prefix38[8] = 0;
  int lpm_update_elem_success38 = lpm_update(lpm2, lpm_prefix38, 57, 1);
  if (!lpm_update_elem_success38) {
    return false;
  }
  uint8_t lpm_prefix39[9];
  lpm_prefix39[0] = 17;
  lpm_prefix39[1] = 0;
  lpm_prefix39[2] = 0;
  lpm_prefix39[3] = 0;
  lpm_prefix39[4] = 6;
  lpm_prefix39[5] = 0;
  lpm_prefix39[6] = 0;
  lpm_prefix39[7] = 0;
  lpm_prefix39[8] = 0;
  int lpm_update_elem_success39 = lpm_update(lpm, lpm_prefix39, 57, 1);
  if (!lpm_update_elem_success39) {
    return false;
  }
  uint8_t lpm_prefix40[9];
  lpm_prefix40[0] = 17;
  lpm_prefix40[1] = 0;
  lpm_prefix40[2] = 0;
  lpm_prefix40[3] = 0;
  lpm_prefix40[4] = 6;
  lpm_prefix40[5] = 0;
  lpm_prefix40[6] = 0;
  lpm_prefix40[7] = 0;
  lpm_prefix40[8] = 0;
  int lpm_update_elem_success40 = lpm_update(lpm2, lpm_prefix40, 57, 1);
  if (!lpm_update_elem_success40) {
    return false;
  }
  uint8_t lpm_prefix41[9];
  lpm_prefix41[0] = 17;
  lpm_prefix41[1] = 0;
  lpm_prefix41[2] = 0;
  lpm_prefix41[3] = 0;
  lpm_prefix41[4] = 7;
  lpm_prefix41[5] = 0;
  lpm_prefix41[6] = 0;
  lpm_prefix41[7] = 0;
  lpm_prefix41[8] = 0;
  int lpm_update_elem_success41 = lpm_update(lpm, lpm_prefix41, 57, 1);
  if (!lpm_update_elem_success41) {
    return false;
  }
  uint8_t lpm_prefix42[9];
  lpm_prefix42[0] = 17;
  lpm_prefix42[1] = 0;
  lpm_prefix42[2] = 0;
  lpm_prefix42[3] = 0;
  lpm_prefix42[4] = 7;
  lpm_prefix42[5] = 0;
  lpm_prefix42[6] = 0;
  lpm_prefix42[7] = 0;
  lpm_prefix42[8] = 0;
  int lpm_update_elem_success42 = lpm_update(lpm2, lpm_prefix42, 57, 1);
  if (!lpm_update_elem_success42) {
    return false;
  }
  uint8_t lpm_prefix43[9];
  lpm_prefix43[0] = 17;
  lpm_prefix43[1] = 0;
  lpm_prefix43[2] = 0;
  lpm_prefix43[3] = 0;
  lpm_prefix43[4] = 8;
  lpm_prefix43[5] = 0;
  lpm_prefix43[6] = 0;
  lpm_prefix43[7] = 0;
  lpm_prefix43[8] = 0;
  int lpm_update_elem_success43 = lpm_update(lpm, lpm_prefix43, 57, 1);
  if (!lpm_update_elem_success43) {
    return false;
  }
  uint8_t lpm_prefix44[9];
  lpm_prefix44[0] = 17;
  lpm_prefix44[1] = 0;
  lpm_prefix44[2] = 0;
  lpm_prefix44[3] = 0;
  lpm_prefix44[4] = 8;
  lpm_prefix44[5] = 0;
  lpm_prefix44[6] = 0;
  lpm_prefix44[7] = 0;
  lpm_prefix44[8] = 0;
  int lpm_update_elem_success44 = lpm_update(lpm2, lpm_prefix44, 57, 1);
  if (!lpm_update_elem_success44) {
    return false;
  }
  uint8_t lpm_prefix45[9];
  lpm_prefix45[0] = 17;
  lpm_prefix45[1] = 0;
  lpm_prefix45[2] = 0;
  lpm_prefix45[3] = 0;
  lpm_prefix45[4] = 9;
  lpm_prefix45[5] = 0;
  lpm_prefix45[6] = 0;
  lpm_prefix45[7] = 0;
  lpm_prefix45[8] = 0;
  int lpm_update_elem_success45 = lpm_update(lpm, lpm_prefix45, 57, 1);
  if (!lpm_update_elem_success45) {
    return false;
  }
  uint8_t lpm_prefix46[9];
  lpm_prefix46[0] = 17;
  lpm_prefix46[1] = 0;
  lpm_prefix46[2] = 0;
  lpm_prefix46[3] = 0;
  lpm_prefix46[4] = 9;
  lpm_prefix46[5] = 0;
  lpm_prefix46[6] = 0;
  lpm_prefix46[7] = 0;
  lpm_prefix46[8] = 0;
  int lpm_update_elem_success46 = lpm_update(lpm2, lpm_prefix46, 57, 1);
  if (!lpm_update_elem_success46) {
    return false;
  }
  uint8_t lpm_prefix47[9];
  lpm_prefix47[0] = 17;
  lpm_prefix47[1] = 0;
  lpm_prefix47[2] = 0;
  lpm_prefix47[3] = 0;
  lpm_prefix47[4] = 10;
  lpm_prefix47[5] = 0;
  lpm_prefix47[6] = 0;
  lpm_prefix47[7] = 0;
  lpm_prefix47[8] = 0;
  int lpm_update_elem_success47 = lpm_update(lpm, lpm_prefix47, 57, 1);
  if (!lpm_update_elem_success47) {
    return false;
  }
  uint8_t lpm_prefix48[9];
  lpm_prefix48[0] = 17;
  lpm_prefix48[1] = 0;
  lpm_prefix48[2] = 0;
  lpm_prefix48[3] = 0;
  lpm_prefix48[4] = 10;
  lpm_prefix48[5] = 0;
  lpm_prefix48[6] = 0;
  lpm_prefix48[7] = 0;
  lpm_prefix48[8] = 0;
  int lpm_update_elem_success48 = lpm_update(lpm2, lpm_prefix48, 57, 1);
  if (!lpm_update_elem_success48) {
    return false;
  }
  uint8_t lpm_prefix49[9];
  lpm_prefix49[0] = 17;
  lpm_prefix49[1] = 0;
  lpm_prefix49[2] = 0;
  lpm_prefix49[3] = 0;
  lpm_prefix49[4] = 11;
  lpm_prefix49[5] = 0;
  lpm_prefix49[6] = 0;
  lpm_prefix49[7] = 0;
  lpm_prefix49[8] = 0;
  int lpm_update_elem_success49 = lpm_update(lpm, lpm_prefix49, 57, 1);
  if (!lpm_update_elem_success49) {
    return false;
  }
  uint8_t lpm_prefix50[9];
  lpm_prefix50[0] = 17;
  lpm_prefix50[1] = 0;
  lpm_prefix50[2] = 0;
  lpm_prefix50[3] = 0;
  lpm_prefix50[4] = 11;
  lpm_prefix50[5] = 0;
  lpm_prefix50[6] = 0;
  lpm_prefix50[7] = 0;
  lpm_prefix50[8] = 0;
  int lpm_update_elem_success50 = lpm_update(lpm2, lpm_prefix50, 57, 1);
  if (!lpm_update_elem_success50) {
    return false;
  }
  uint8_t lpm_prefix51[9];
  lpm_prefix51[0] = 17;
  lpm_prefix51[1] = 0;
  lpm_prefix51[2] = 0;
  lpm_prefix51[3] = 0;
  lpm_prefix51[4] = 12;
  lpm_prefix51[5] = 0;
  lpm_prefix51[6] = 0;
  lpm_prefix51[7] = 0;
  lpm_prefix51[8] = 0;
  int lpm_update_elem_success51 = lpm_update(lpm, lpm_prefix51, 57, 1);
  if (!lpm_update_elem_success51) {
    return false;
  }
  uint8_t lpm_prefix52[9];
  lpm_prefix52[0] = 17;
  lpm_prefix52[1] = 0;
  lpm_prefix52[2] = 0;
  lpm_prefix52[3] = 0;
  lpm_prefix52[4] = 12;
  lpm_prefix52[5] = 0;
  lpm_prefix52[6] = 0;
  lpm_prefix52[7] = 0;
  lpm_prefix52[8] = 0;
  int lpm_update_elem_success52 = lpm_update(lpm2, lpm_prefix52, 57, 1);
  if (!lpm_update_elem_success52) {
    return false;
  }
  uint8_t lpm_prefix53[9];
  lpm_prefix53[0] = 17;
  lpm_prefix53[1] = 0;
  lpm_prefix53[2] = 0;
  lpm_prefix53[3] = 0;
  lpm_prefix53[4] = 13;
  lpm_prefix53[5] = 0;
  lpm_prefix53[6] = 0;
  lpm_prefix53[7] = 0;
  lpm_prefix53[8] = 0;
  int lpm_update_elem_success53 = lpm_update(lpm, lpm_prefix53, 57, 1);
  if (!lpm_update_elem_success53) {
    return false;
  }
  uint8_t lpm_prefix54[9];
  lpm_prefix54[0] = 17;
  lpm_prefix54[1] = 0;
  lpm_prefix54[2] = 0;
  lpm_prefix54[3] = 0;
  lpm_prefix54[4] = 13;
  lpm_prefix54[5] = 0;
  lpm_prefix54[6] = 0;
  lpm_prefix54[7] = 0;
  lpm_prefix54[8] = 0;
  int lpm_update_elem_success54 = lpm_update(lpm2, lpm_prefix54, 57, 1);
  if (!lpm_update_elem_success54) {
    return false;
  }
  uint8_t lpm_prefix55[9];
  lpm_prefix55[0] = 17;
  lpm_prefix55[1] = 0;
  lpm_prefix55[2] = 0;
  lpm_prefix55[3] = 0;
  lpm_prefix55[4] = 14;
  lpm_prefix55[5] = 0;
  lpm_prefix55[6] = 0;
  lpm_prefix55[7] = 0;
  lpm_prefix55[8] = 0;
  int lpm_update_elem_success55 = lpm_update(lpm, lpm_prefix55, 57, 1);
  if (!lpm_update_elem_success55) {
    return false;
  }
  uint8_t lpm_prefix56[9];
  lpm_prefix56[0] = 17;
  lpm_prefix56[1] = 0;
  lpm_prefix56[2] = 0;
  lpm_prefix56[3] = 0;
  lpm_prefix56[4] = 14;
  lpm_prefix56[5] = 0;
  lpm_prefix56[6] = 0;
  lpm_prefix56[7] = 0;
  lpm_prefix56[8] = 0;
  int lpm_update_elem_success56 = lpm_update(lpm2, lpm_prefix56, 57, 1);
  if (!lpm_update_elem_success56) {
    return false;
  }
  ports.push_back(31);
  ports.push_back(30);
  ports.push_back(29);
  ports.push_back(12);
  ports.push_back(11);
  ports.push_back(10);
  ports.push_back(9);
  ports.push_back(8);
  ports.push_back(7);
  ports.push_back(6);
  ports.push_back(5);
  ports.push_back(4);
  ports.push_back(3);
  ports.push_back(2);
  ports.push_back(1);
  ports.push_back(0);
  ports.push_back(13);
  ports.push_back(14);
  ports.push_back(15);
  ports.push_back(16);
  ports.push_back(17);
  ports.push_back(18);
  ports.push_back(19);
  ports.push_back(20);
  ports.push_back(21);
  ports.push_back(22);
  ports.push_back(23);
  ports.push_back(24);
  ports.push_back(25);
  ports.push_back(26);
  ports.push_back(27);
  ports.push_back(28);
  forwarding_stats_per_route_op.insert({130, PortStats{}});
  forwarding_stats_per_route_op.insert({128, PortStats{}});
  forwarding_stats_per_route_op.insert({125, PortStats{}});
  forwarding_stats_per_route_op.insert({99, PortStats{}});
  forwarding_stats_per_route_op.insert({121, PortStats{}});
  forwarding_stats_per_route_op.insert({95, PortStats{}});
  forwarding_stats_per_route_op.insert({119, PortStats{}});
  forwarding_stats_per_route_op.insert({93, PortStats{}});
  forwarding_stats_per_route_op.insert({109, PortStats{}});
  forwarding_stats_per_route_op.insert({83, PortStats{}});
  node_pkt_counter.insert({130, 0});
  node_pkt_counter.insert({129, 0});
  node_pkt_counter.insert({128, 0});
  node_pkt_counter.insert({127, 0});
  node_pkt_counter.insert({126, 0});
  node_pkt_counter.insert({125, 0});
  node_pkt_counter.insert({124, 0});
  node_pkt_counter.insert({123, 0});
  node_pkt_counter.insert({122, 0});
  node_pkt_counter.insert({91, 0});
  node_pkt_counter.insert({90, 0});
  node_pkt_counter.insert({89, 0});
  node_pkt_counter.insert({88, 0});
  node_pkt_counter.insert({87, 0});
  node_pkt_counter.insert({86, 0});
  node_pkt_counter.insert({85, 0});
  node_pkt_counter.insert({84, 0});
  node_pkt_counter.insert({83, 0});
  node_pkt_counter.insert({82, 0});
  node_pkt_counter.insert({81, 0});
  node_pkt_counter.insert({80, 0});
  node_pkt_counter.insert({79, 0});
  node_pkt_counter.insert({78, 0});
  node_pkt_counter.insert({77, 0});
  node_pkt_counter.insert({76, 0});
  node_pkt_counter.insert({64, 0});
  node_pkt_counter.insert({65, 0});
  node_pkt_counter.insert({66, 0});
  node_pkt_counter.insert({67, 0});
  node_pkt_counter.insert({68, 0});
  node_pkt_counter.insert({69, 0});
  node_pkt_counter.insert({70, 0});
  node_pkt_counter.insert({71, 0});
  node_pkt_counter.insert({72, 0});
  node_pkt_counter.insert({131, 0});
  node_pkt_counter.insert({73, 0});
  node_pkt_counter.insert({74, 0});
  node_pkt_counter.insert({75, 0});
  node_pkt_counter.insert({92, 0});
  node_pkt_counter.insert({93, 0});
  node_pkt_counter.insert({94, 0});
  node_pkt_counter.insert({95, 0});
  node_pkt_counter.insert({96, 0});
  node_pkt_counter.insert({97, 0});
  node_pkt_counter.insert({98, 0});
  node_pkt_counter.insert({99, 0});
  node_pkt_counter.insert({100, 0});
  node_pkt_counter.insert({101, 0});
  node_pkt_counter.insert({102, 0});
  node_pkt_counter.insert({103, 0});
  node_pkt_counter.insert({104, 0});
  node_pkt_counter.insert({105, 0});
  node_pkt_counter.insert({106, 0});
  node_pkt_counter.insert({107, 0});
  node_pkt_counter.insert({108, 0});
  node_pkt_counter.insert({109, 0});
  node_pkt_counter.insert({110, 0});
  node_pkt_counter.insert({111, 0});
  node_pkt_counter.insert({112, 0});
  node_pkt_counter.insert({113, 0});
  node_pkt_counter.insert({114, 0});
  node_pkt_counter.insert({115, 0});
  node_pkt_counter.insert({116, 0});
  node_pkt_counter.insert({117, 0});
  node_pkt_counter.insert({118, 0});
  node_pkt_counter.insert({119, 0});
  node_pkt_counter.insert({120, 0});
  node_pkt_counter.insert({121, 0});
  return true;
}


int nf_process(uint16_t device, uint8_t *buffer, uint16_t packet_length, time_ns_t now) {
  // BDDNode 64
  inc_path_counter(64);
  uint8_t* hdr;
  packet_borrow_next_chunk(buffer, 14, (void**)&hdr);
  // BDDNode 65
  inc_path_counter(65);
  if (((8) == (*(uint16_t*)(uint16_t*)(hdr+12))) & ((20ULL) <= ((uint16_t)((uint32_t)((4294967282) + ((uint16_t)(packet_length & 65535))))))) {
    // BDDNode 66
    inc_path_counter(66);
    uint8_t* hdr2;
    packet_borrow_next_chunk(buffer, 20, (void**)&hdr2);
    // BDDNode 67
    inc_path_counter(67);
    if ((((6) == (*(hdr2+9))) | ((17) == (*(hdr2+9)))) & ((4ULL) <= ((uint32_t)((4294967262) + ((uint16_t)(packet_length & 65535)))))) {
      // BDDNode 68
      inc_path_counter(68);
      uint8_t* hdr3;
      packet_borrow_next_chunk(buffer, 4, (void**)&hdr3);
      // BDDNode 69
      inc_path_counter(69);
      uint8_t obj[13];
      obj[0] = *(hdr2+12);
      obj[1] = *(hdr2+13);
      obj[2] = *(hdr2+14);
      obj[3] = *(hdr2+15);
      obj[4] = *(hdr2+16);
      obj[5] = *(hdr2+17);
      obj[6] = *(hdr2+18);
      obj[7] = *(hdr2+19);
      obj[8] = *(hdr3+0);
      obj[9] = *(hdr3+1);
      obj[10] = *(hdr3+2);
      obj[11] = *(hdr3+3);
      obj[12] = *(hdr2+9);
      const struct symmetric_pair hash_pairs[] = {{0, 4, 4}, {8, 10, 2}};
      uint32_t hash = hash_obj_symmetric(obj, 13, hash_pairs, 2);
      // BDDNode 70
      inc_path_counter(70);
      uint8_t* vector_cell = 0;
      vector_borrow(vector, (hash) & (65535), (void**)&vector_cell);
      uint64_t vector_value_out = *(uint64_t*)vector_cell;
      // BDDNode 71
      inc_path_counter(71);
      if (((vector_value_out & 4294967295) != (hash)) & ((((now>>16) & 0) - ((vector_value_out>>32) & 0)) < (15258))) {
        // BDDNode 72
        inc_path_counter(72);
        // BDDNode 131
        inc_path_counter(131);
        uint32_t unrolled = (uint16_t)((hash>>16) & 65535);
        // BDDNode 73
        inc_path_counter(73);
        uint8_t* vector_cell2 = 0;
        vector_borrow(vector4, (unrolled) & (65535), (void**)&vector_cell2);
        uint32_t vector_value_out2 = *(uint32_t*)vector_cell2;
        // BDDNode 74
        inc_path_counter(74);
        uint32_t now_slice = (now>>16) & 0;
        memcpy((void*)vector_cell2, (void*)&now_slice, 4);
        // BDDNode 75
        inc_path_counter(75);
        uint8_t* vector_cell3 = 0;
        vector_borrow(vector5, (unrolled) & (65535), (void**)&vector_cell3);
        uint32_t vector_value_out3 = *(uint32_t*)vector_cell3;
        // BDDNode 76
        inc_path_counter(76);
        if ((((now_slice) - (vector_value_out2)) < (15258)) & ((14) != (vector_value_out3))) {
          // BDDNode 77
          inc_path_counter(77);
          *(uint32_t*)vector_cell3 = (1) + (vector_value_out3);
          // BDDNode 78
          inc_path_counter(78);
          uint8_t* vector_cell4 = 0;
          vector_borrow(vector6, (unrolled) & (65535), (void**)&vector_cell4);
          uint32_t vector_value_out4 = *(uint32_t*)vector_cell4;
          // BDDNode 79
          inc_path_counter(79);
          *(uint32_t*)vector_cell4 = (vector_value_out4) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
          // BDDNode 80
          inc_path_counter(80);
          packet_return_chunk(buffer, hdr3);
          // BDDNode 81
          inc_path_counter(81);
          packet_return_chunk(buffer, hdr2);
          // BDDNode 82
          inc_path_counter(82);
          packet_return_chunk(buffer, hdr);
          // BDDNode 83
          inc_path_counter(83);
          forwarding_stats_per_route_op[83].inc_fwd(device & 65535);
          return device & 65535;
        } else {
          // BDDNode 84
          inc_path_counter(84);
          *(uint32_t*)vector_cell3 = 1;
          // BDDNode 85
          inc_path_counter(85);
          uint8_t* vector_cell5 = 0;
          vector_borrow(vector6, (unrolled) & (65535), (void**)&vector_cell5);
          uint32_t vector_value_out5 = *(uint32_t*)vector_cell5;
          // BDDNode 86
          inc_path_counter(86);
          *(uint32_t*)vector_cell5 = (uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))));
          // BDDNode 87
          inc_path_counter(87);
          if ((0) != (vector_value_out3)) {
            // BDDNode 88
            inc_path_counter(88);
            uint8_t lpm_key[9];
            lpm_key[0] = *(obj+12);
            lpm_key[1] = (vector_value_out3>>24) & 255;
            lpm_key[2] = (vector_value_out3>>16) & 255;
            lpm_key[3] = (vector_value_out3>>8) & 255;
            lpm_key[4] = vector_value_out3 & 255;
            lpm_key[5] = (vector_value_out5>>24) & 255;
            lpm_key[6] = (vector_value_out5>>16) & 255;
            lpm_key[7] = (vector_value_out5>>8) & 255;
            lpm_key[8] = vector_value_out5 & 255;
            int lpm_value;
            int lpm_lookup_match = lpm_lookup(lpm2, lpm_key, &lpm_value);
            // BDDNode 89
            inc_path_counter(89);
            packet_return_chunk(buffer, hdr3);
            // BDDNode 90
            inc_path_counter(90);
            packet_return_chunk(buffer, hdr2);
            // BDDNode 91
            inc_path_counter(91);
            if ((0) == (lpm_lookup_match)) {
              // BDDNode 92
              inc_path_counter(92);
              hdr[6] = 171;
              hdr[7] = 171;
              hdr[8] = 171;
              hdr[9] = 171;
              hdr[10] = 171;
              hdr[11] = 171;
              packet_return_chunk(buffer, hdr);
              // BDDNode 93
              inc_path_counter(93);
              forwarding_stats_per_route_op[93].inc_fwd(device & 65535);
              return device & 65535;
            } else {
              // BDDNode 94
              inc_path_counter(94);
              packet_return_chunk(buffer, hdr);
              // BDDNode 95
              inc_path_counter(95);
              forwarding_stats_per_route_op[95].inc_fwd(device & 65535);
              return device & 65535;
            } // (0) == (lpm_lookup_match)
          } else {
            // BDDNode 96
            inc_path_counter(96);
            packet_return_chunk(buffer, hdr3);
            // BDDNode 97
            inc_path_counter(97);
            packet_return_chunk(buffer, hdr2);
            // BDDNode 98
            inc_path_counter(98);
            packet_return_chunk(buffer, hdr);
            // BDDNode 99
            inc_path_counter(99);
            forwarding_stats_per_route_op[99].inc_fwd(device & 65535);
            return device & 65535;
          } // (0) != (vector_value_out3)
        } // (((now_slice) - (vector_value_out2)) < (15258)) & ((14) != (vector_value_out3))
      } else {
        // BDDNode 100
        inc_path_counter(100);
        vector_cell[0] = hash & 255;
        vector_cell[1] = (hash>>8) & 255;
        vector_cell[2] = (hash>>16) & 255;
        vector_cell[3] = (hash>>24) & 255;
        vector_cell[4] = (now>>16) & 255;
        vector_cell[5] = (now>>24) & 255;
        vector_cell[6] = (now>>32) & 255;
        vector_cell[7] = (now>>40) & 255;
        // BDDNode 101
        inc_path_counter(101);
        uint8_t* vector_cell6 = 0;
        vector_borrow(vector2, (hash) & (65535), (void**)&vector_cell6);
        uint32_t vector_value_out6 = *(uint32_t*)vector_cell6;
        // BDDNode 102
        inc_path_counter(102);
        if (((((now>>16) & 0) - ((vector_value_out>>32) & 0)) < (15258)) & ((14) != (vector_value_out6))) {
          // BDDNode 103
          inc_path_counter(103);
          *(uint32_t*)vector_cell6 = (1) + (vector_value_out6);
          // BDDNode 104
          inc_path_counter(104);
          uint8_t* vector_cell7 = 0;
          vector_borrow(vector3, (hash) & (65535), (void**)&vector_cell7);
          uint32_t vector_value_out7 = *(uint32_t*)vector_cell7;
          // BDDNode 105
          inc_path_counter(105);
          *(uint32_t*)vector_cell7 = (vector_value_out7) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
          // BDDNode 106
          inc_path_counter(106);
          packet_return_chunk(buffer, hdr3);
          // BDDNode 107
          inc_path_counter(107);
          packet_return_chunk(buffer, hdr2);
          // BDDNode 108
          inc_path_counter(108);
          packet_return_chunk(buffer, hdr);
          // BDDNode 109
          inc_path_counter(109);
          forwarding_stats_per_route_op[109].inc_fwd(device & 65535);
          return device & 65535;
        } else {
          // BDDNode 110
          inc_path_counter(110);
          *(uint32_t*)vector_cell6 = 1;
          // BDDNode 111
          inc_path_counter(111);
          uint8_t* vector_cell8 = 0;
          vector_borrow(vector3, (hash) & (65535), (void**)&vector_cell8);
          uint32_t vector_value_out8 = *(uint32_t*)vector_cell8;
          // BDDNode 112
          inc_path_counter(112);
          *(uint32_t*)vector_cell8 = (uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))));
          // BDDNode 113
          inc_path_counter(113);
          if ((0) != (vector_value_out6)) {
            // BDDNode 114
            inc_path_counter(114);
            uint8_t lpm_key2[9];
            lpm_key2[0] = *(obj+12);
            lpm_key2[1] = (vector_value_out6>>24) & 255;
            lpm_key2[2] = (vector_value_out6>>16) & 255;
            lpm_key2[3] = (vector_value_out6>>8) & 255;
            lpm_key2[4] = vector_value_out6 & 255;
            lpm_key2[5] = (vector_value_out8>>24) & 255;
            lpm_key2[6] = (vector_value_out8>>16) & 255;
            lpm_key2[7] = (vector_value_out8>>8) & 255;
            lpm_key2[8] = vector_value_out8 & 255;
            int lpm_value2;
            int lpm_lookup_match2 = lpm_lookup(lpm, lpm_key2, &lpm_value2);
            // BDDNode 115
            inc_path_counter(115);
            packet_return_chunk(buffer, hdr3);
            // BDDNode 116
            inc_path_counter(116);
            packet_return_chunk(buffer, hdr2);
            // BDDNode 117
            inc_path_counter(117);
            if ((0) == (lpm_lookup_match2)) {
              // BDDNode 118
              inc_path_counter(118);
              hdr[6] = 171;
              hdr[7] = 171;
              hdr[8] = 171;
              hdr[9] = 171;
              hdr[10] = 171;
              hdr[11] = 171;
              packet_return_chunk(buffer, hdr);
              // BDDNode 119
              inc_path_counter(119);
              forwarding_stats_per_route_op[119].inc_fwd(device & 65535);
              return device & 65535;
            } else {
              // BDDNode 120
              inc_path_counter(120);
              packet_return_chunk(buffer, hdr);
              // BDDNode 121
              inc_path_counter(121);
              forwarding_stats_per_route_op[121].inc_fwd(device & 65535);
              return device & 65535;
            } // (0) == (lpm_lookup_match2)
          } else {
            // BDDNode 122
            inc_path_counter(122);
            packet_return_chunk(buffer, hdr3);
            // BDDNode 123
            inc_path_counter(123);
            packet_return_chunk(buffer, hdr2);
            // BDDNode 124
            inc_path_counter(124);
            packet_return_chunk(buffer, hdr);
            // BDDNode 125
            inc_path_counter(125);
            forwarding_stats_per_route_op[125].inc_fwd(device & 65535);
            return device & 65535;
          } // (0) != (vector_value_out6)
        } // ((((now>>16) & 0) - ((vector_value_out>>32) & 0)) < (15258)) & ((14) != (vector_value_out6))
      } // ((vector_value_out & 4294967295) != (hash)) & ((((now>>16) & 0) - ((vector_value_out>>32) & 0)) < (15258))
    } else {
      // BDDNode 126
      inc_path_counter(126);
      packet_return_chunk(buffer, hdr2);
      // BDDNode 127
      inc_path_counter(127);
      packet_return_chunk(buffer, hdr);
      // BDDNode 128
      inc_path_counter(128);
      forwarding_stats_per_route_op[128].inc_drop();
      return DROP;
    } // (((6) == (*(hdr2+9))) | ((17) == (*(hdr2+9)))) & ((4ULL) <= ((uint32_t)((4294967262) + ((uint16_t)(packet_length & 65535)))))
  } else {
    // BDDNode 129
    inc_path_counter(129);
    packet_return_chunk(buffer, hdr);
    // BDDNode 130
    inc_path_counter(130);
    forwarding_stats_per_route_op[130].inc_drop();
    return DROP;
  } // ((8) == (*(uint16_t*)(uint16_t*)(hdr+12))) & ((20ULL) <= ((uint16_t)((uint32_t)((4294967282) + ((uint16_t)(packet_length & 65535))))))
}
