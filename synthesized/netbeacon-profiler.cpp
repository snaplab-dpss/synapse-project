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

struct DecisionTree *decision_tree;
struct DecisionTree *decision_tree2;
struct DecisionTree *decision_tree3;
struct DecisionTree *decision_tree4;
struct DecisionTree *decision_tree5;
struct DecisionTree *decision_tree6;
struct DecisionTree *decision_tree7;
struct DecisionTree *decision_tree8;
struct DecisionTree *decision_tree9;
struct Vector *vector;
struct Vector *vector2;
struct Vector *vector3;
struct Vector *vector4;
struct Vector *vector5;
struct Vector *vector6;
struct Vector *vector7;
struct Vector *vector8;
struct Vector *vector9;
struct Vector *vector10;
struct Vector *vector11;
struct Vector *vector12;
struct Cache *cache;


bool nf_init() {
  uint8_t max_bins[28];
  max_bins[0] = 2;
  max_bins[1] = 0;
  max_bins[2] = 0;
  max_bins[3] = 0;
  max_bins[4] = 69;
  max_bins[5] = 0;
  max_bins[6] = 0;
  max_bins[7] = 0;
  max_bins[8] = 9;
  max_bins[9] = 0;
  max_bins[10] = 0;
  max_bins[11] = 0;
  max_bins[12] = 42;
  max_bins[13] = 0;
  max_bins[14] = 0;
  max_bins[15] = 0;
  max_bins[16] = 4;
  max_bins[17] = 0;
  max_bins[18] = 0;
  max_bins[19] = 0;
  max_bins[20] = 14;
  max_bins[21] = 0;
  max_bins[22] = 0;
  max_bins[23] = 0;
  max_bins[24] = 7;
  max_bins[25] = 0;
  max_bins[26] = 0;
  max_bins[27] = 0;
  int decision_tree_alloc_success = decision_tree_allocate(512, 7, (const uint32_t *)max_bins, &decision_tree);
  if (!decision_tree_alloc_success) {
    return false;
  }
  int decision_tree_load_success = decision_tree_from_file(decision_tree, "models/flow-size.tree");
  if (!decision_tree_load_success) {
    return false;
  }
  uint8_t max_bins2[28];
  max_bins2[0] = 2;
  max_bins2[1] = 0;
  max_bins2[2] = 0;
  max_bins2[3] = 0;
  max_bins2[4] = 90;
  max_bins2[5] = 0;
  max_bins2[6] = 0;
  max_bins2[7] = 0;
  max_bins2[8] = 16;
  max_bins2[9] = 0;
  max_bins2[10] = 0;
  max_bins2[11] = 0;
  max_bins2[12] = 48;
  max_bins2[13] = 0;
  max_bins2[14] = 0;
  max_bins2[15] = 0;
  max_bins2[16] = 3;
  max_bins2[17] = 0;
  max_bins2[18] = 0;
  max_bins2[19] = 0;
  max_bins2[20] = 35;
  max_bins2[21] = 0;
  max_bins2[22] = 0;
  max_bins2[23] = 0;
  max_bins2[24] = 68;
  max_bins2[25] = 0;
  max_bins2[26] = 0;
  max_bins2[27] = 0;
  int decision_tree_alloc_success2 = decision_tree_allocate(1024, 7, (const uint32_t *)max_bins2, &decision_tree2);
  if (!decision_tree_alloc_success2) {
    return false;
  }
  int decision_tree_load_success2 = decision_tree_from_file(decision_tree2, "models/packet.tree");
  if (!decision_tree_load_success2) {
    return false;
  }
  uint8_t max_bins3[28];
  max_bins3[0] = 3;
  max_bins3[1] = 0;
  max_bins3[2] = 0;
  max_bins3[3] = 0;
  max_bins3[4] = 3;
  max_bins3[5] = 0;
  max_bins3[6] = 0;
  max_bins3[7] = 0;
  max_bins3[8] = 48;
  max_bins3[9] = 0;
  max_bins3[10] = 0;
  max_bins3[11] = 0;
  max_bins3[12] = 55;
  max_bins3[13] = 0;
  max_bins3[14] = 0;
  max_bins3[15] = 0;
  max_bins3[16] = 46;
  max_bins3[17] = 0;
  max_bins3[18] = 0;
  max_bins3[19] = 0;
  max_bins3[20] = 72;
  max_bins3[21] = 0;
  max_bins3[22] = 0;
  max_bins3[23] = 0;
  max_bins3[24] = 41;
  max_bins3[25] = 0;
  max_bins3[26] = 0;
  max_bins3[27] = 0;
  int decision_tree_alloc_success3 = decision_tree_allocate(1024, 7, (const uint32_t *)max_bins3, &decision_tree3);
  if (!decision_tree_alloc_success3) {
    return false;
  }
  int decision_tree_load_success3 = decision_tree_from_file(decision_tree3, "models/flow-2.tree");
  if (!decision_tree_load_success3) {
    return false;
  }
  uint8_t max_bins4[28];
  max_bins4[0] = 5;
  max_bins4[1] = 0;
  max_bins4[2] = 0;
  max_bins4[3] = 0;
  max_bins4[4] = 3;
  max_bins4[5] = 0;
  max_bins4[6] = 0;
  max_bins4[7] = 0;
  max_bins4[8] = 68;
  max_bins4[9] = 0;
  max_bins4[10] = 0;
  max_bins4[11] = 0;
  max_bins4[12] = 66;
  max_bins4[13] = 0;
  max_bins4[14] = 0;
  max_bins4[15] = 0;
  max_bins4[16] = 35;
  max_bins4[17] = 0;
  max_bins4[18] = 0;
  max_bins4[19] = 0;
  max_bins4[20] = 49;
  max_bins4[21] = 0;
  max_bins4[22] = 0;
  max_bins4[23] = 0;
  max_bins4[24] = 75;
  max_bins4[25] = 0;
  max_bins4[26] = 0;
  max_bins4[27] = 0;
  int decision_tree_alloc_success4 = decision_tree_allocate(1024, 7, (const uint32_t *)max_bins4, &decision_tree4);
  if (!decision_tree_alloc_success4) {
    return false;
  }
  int decision_tree_load_success4 = decision_tree_from_file(decision_tree4, "models/flow-4.tree");
  if (!decision_tree_load_success4) {
    return false;
  }
  uint8_t max_bins5[28];
  max_bins5[0] = 8;
  max_bins5[1] = 0;
  max_bins5[2] = 0;
  max_bins5[3] = 0;
  max_bins5[4] = 5;
  max_bins5[5] = 0;
  max_bins5[6] = 0;
  max_bins5[7] = 0;
  max_bins5[8] = 61;
  max_bins5[9] = 0;
  max_bins5[10] = 0;
  max_bins5[11] = 0;
  max_bins5[12] = 79;
  max_bins5[13] = 0;
  max_bins5[14] = 0;
  max_bins5[15] = 0;
  max_bins5[16] = 27;
  max_bins5[17] = 0;
  max_bins5[18] = 0;
  max_bins5[19] = 0;
  max_bins5[20] = 67;
  max_bins5[21] = 0;
  max_bins5[22] = 0;
  max_bins5[23] = 0;
  max_bins5[24] = 59;
  max_bins5[25] = 0;
  max_bins5[26] = 0;
  max_bins5[27] = 0;
  int decision_tree_alloc_success5 = decision_tree_allocate(1024, 7, (const uint32_t *)max_bins5, &decision_tree5);
  if (!decision_tree_alloc_success5) {
    return false;
  }
  int decision_tree_load_success5 = decision_tree_from_file(decision_tree5, "models/flow-8.tree");
  if (!decision_tree_load_success5) {
    return false;
  }
  uint8_t max_bins6[28];
  max_bins6[0] = 17;
  max_bins6[1] = 0;
  max_bins6[2] = 0;
  max_bins6[3] = 0;
  max_bins6[4] = 4;
  max_bins6[5] = 0;
  max_bins6[6] = 0;
  max_bins6[7] = 0;
  max_bins6[8] = 37;
  max_bins6[9] = 0;
  max_bins6[10] = 0;
  max_bins6[11] = 0;
  max_bins6[12] = 48;
  max_bins6[13] = 0;
  max_bins6[14] = 0;
  max_bins6[15] = 0;
  max_bins6[16] = 14;
  max_bins6[17] = 0;
  max_bins6[18] = 0;
  max_bins6[19] = 0;
  max_bins6[20] = 37;
  max_bins6[21] = 0;
  max_bins6[22] = 0;
  max_bins6[23] = 0;
  max_bins6[24] = 46;
  max_bins6[25] = 0;
  max_bins6[26] = 0;
  max_bins6[27] = 0;
  int decision_tree_alloc_success6 = decision_tree_allocate(512, 7, (const uint32_t *)max_bins6, &decision_tree6);
  if (!decision_tree_alloc_success6) {
    return false;
  }
  int decision_tree_load_success6 = decision_tree_from_file(decision_tree6, "models/flow-32.tree");
  if (!decision_tree_load_success6) {
    return false;
  }
  uint8_t max_bins7[28];
  max_bins7[0] = 17;
  max_bins7[1] = 0;
  max_bins7[2] = 0;
  max_bins7[3] = 0;
  max_bins7[4] = 4;
  max_bins7[5] = 0;
  max_bins7[6] = 0;
  max_bins7[7] = 0;
  max_bins7[8] = 37;
  max_bins7[9] = 0;
  max_bins7[10] = 0;
  max_bins7[11] = 0;
  max_bins7[12] = 22;
  max_bins7[13] = 0;
  max_bins7[14] = 0;
  max_bins7[15] = 0;
  max_bins7[16] = 7;
  max_bins7[17] = 0;
  max_bins7[18] = 0;
  max_bins7[19] = 0;
  max_bins7[20] = 19;
  max_bins7[21] = 0;
  max_bins7[22] = 0;
  max_bins7[23] = 0;
  max_bins7[24] = 27;
  max_bins7[25] = 0;
  max_bins7[26] = 0;
  max_bins7[27] = 0;
  int decision_tree_alloc_success7 = decision_tree_allocate(512, 7, (const uint32_t *)max_bins7, &decision_tree7);
  if (!decision_tree_alloc_success7) {
    return false;
  }
  int decision_tree_load_success7 = decision_tree_from_file(decision_tree7, "models/flow-256.tree");
  if (!decision_tree_load_success7) {
    return false;
  }
  uint8_t max_bins8[28];
  max_bins8[0] = 10;
  max_bins8[1] = 0;
  max_bins8[2] = 0;
  max_bins8[3] = 0;
  max_bins8[4] = 8;
  max_bins8[5] = 0;
  max_bins8[6] = 0;
  max_bins8[7] = 0;
  max_bins8[8] = 14;
  max_bins8[9] = 0;
  max_bins8[10] = 0;
  max_bins8[11] = 0;
  max_bins8[12] = 18;
  max_bins8[13] = 0;
  max_bins8[14] = 0;
  max_bins8[15] = 0;
  max_bins8[16] = 7;
  max_bins8[17] = 0;
  max_bins8[18] = 0;
  max_bins8[19] = 0;
  max_bins8[20] = 15;
  max_bins8[21] = 0;
  max_bins8[22] = 0;
  max_bins8[23] = 0;
  max_bins8[24] = 21;
  max_bins8[25] = 0;
  max_bins8[26] = 0;
  max_bins8[27] = 0;
  int decision_tree_alloc_success8 = decision_tree_allocate(256, 7, (const uint32_t *)max_bins8, &decision_tree8);
  if (!decision_tree_alloc_success8) {
    return false;
  }
  int decision_tree_load_success8 = decision_tree_from_file(decision_tree8, "models/flow-512.tree");
  if (!decision_tree_load_success8) {
    return false;
  }
  uint8_t max_bins9[28];
  max_bins9[0] = 31;
  max_bins9[1] = 0;
  max_bins9[2] = 0;
  max_bins9[3] = 0;
  max_bins9[4] = 18;
  max_bins9[5] = 0;
  max_bins9[6] = 0;
  max_bins9[7] = 0;
  max_bins9[8] = 28;
  max_bins9[9] = 0;
  max_bins9[10] = 0;
  max_bins9[11] = 0;
  max_bins9[12] = 16;
  max_bins9[13] = 0;
  max_bins9[14] = 0;
  max_bins9[15] = 0;
  max_bins9[16] = 6;
  max_bins9[17] = 0;
  max_bins9[18] = 0;
  max_bins9[19] = 0;
  max_bins9[20] = 13;
  max_bins9[21] = 0;
  max_bins9[22] = 0;
  max_bins9[23] = 0;
  max_bins9[24] = 29;
  max_bins9[25] = 0;
  max_bins9[26] = 0;
  max_bins9[27] = 0;
  int decision_tree_alloc_success9 = decision_tree_allocate(512, 7, (const uint32_t *)max_bins9, &decision_tree9);
  if (!decision_tree_alloc_success9) {
    return false;
  }
  int decision_tree_load_success9 = decision_tree_from_file(decision_tree9, "models/flow-2048.tree");
  if (!decision_tree_load_success9) {
    return false;
  }
  int vector_alloc_success = vector_allocate(4, 65536, &vector);
  if (!vector_alloc_success) {
    return false;
  }
  int vector_alloc_success2 = vector_allocate(1, 65536, &vector2);
  if (!vector_alloc_success2) {
    return false;
  }
  int vector_alloc_success3 = vector_allocate(4, 65536, &vector3);
  if (!vector_alloc_success3) {
    return false;
  }
  int vector_alloc_success4 = vector_allocate(2, 65536, &vector4);
  if (!vector_alloc_success4) {
    return false;
  }
  int vector_alloc_success5 = vector_allocate(4, 65536, &vector5);
  if (!vector_alloc_success5) {
    return false;
  }
  int vector_alloc_success6 = vector_allocate(2, 65536, &vector6);
  if (!vector_alloc_success6) {
    return false;
  }
  int vector_alloc_success7 = vector_allocate(2, 65536, &vector7);
  if (!vector_alloc_success7) {
    return false;
  }
  int vector_alloc_success8 = vector_allocate(2, 65536, &vector8);
  if (!vector_alloc_success8) {
    return false;
  }
  int vector_alloc_success9 = vector_allocate(1, 65536, &vector9);
  if (!vector_alloc_success9) {
    return false;
  }
  int vector_alloc_success10 = vector_allocate(4, 65536, &vector10);
  if (!vector_alloc_success10) {
    return false;
  }
  int vector_alloc_success11 = vector_allocate(4, 65536, &vector11);
  if (!vector_alloc_success11) {
    return false;
  }
  int vector_alloc_success12 = vector_allocate(1, 65536, &vector12);
  if (!vector_alloc_success12) {
    return false;
  }
  int cache_alloc_success = cache_allocate(3000, 13, &cache);
  if (!cache_alloc_success) {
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
  forwarding_stats_per_route_op.insert({243, PortStats{}});
  forwarding_stats_per_route_op.insert({234, PortStats{}});
  forwarding_stats_per_route_op.insert({226, PortStats{}});
  forwarding_stats_per_route_op.insert({218, PortStats{}});
  forwarding_stats_per_route_op.insert({59, PortStats{}});
  forwarding_stats_per_route_op.insert({202, PortStats{}});
  forwarding_stats_per_route_op.insert({86, PortStats{}});
  forwarding_stats_per_route_op.insert({138, PortStats{}});
  forwarding_stats_per_route_op.insert({91, PortStats{}});
  forwarding_stats_per_route_op.insert({106, PortStats{}});
  forwarding_stats_per_route_op.insert({245, PortStats{}});
  forwarding_stats_per_route_op.insert({158, PortStats{}});
  forwarding_stats_per_route_op.insert({239, PortStats{}});
  forwarding_stats_per_route_op.insert({210, PortStats{}});
  forwarding_stats_per_route_op.insert({133, PortStats{}});
  forwarding_stats_per_route_op.insert({37, PortStats{}});
  forwarding_stats_per_route_op.insert({153, PortStats{}});
  forwarding_stats_per_route_op.insert({186, PortStats{}});
  forwarding_stats_per_route_op.insert({194, PortStats{}});
  node_pkt_counter.insert({245, 0});
  node_pkt_counter.insert({244, 0});
  node_pkt_counter.insert({243, 0});
  node_pkt_counter.insert({242, 0});
  node_pkt_counter.insert({241, 0});
  node_pkt_counter.insert({240, 0});
  node_pkt_counter.insert({239, 0});
  node_pkt_counter.insert({238, 0});
  node_pkt_counter.insert({237, 0});
  node_pkt_counter.insert({236, 0});
  node_pkt_counter.insert({235, 0});
  node_pkt_counter.insert({234, 0});
  node_pkt_counter.insert({233, 0});
  node_pkt_counter.insert({232, 0});
  node_pkt_counter.insert({231, 0});
  node_pkt_counter.insert({230, 0});
  node_pkt_counter.insert({229, 0});
  node_pkt_counter.insert({270, 0});
  node_pkt_counter.insert({269, 0});
  node_pkt_counter.insert({228, 0});
  node_pkt_counter.insert({268, 0});
  node_pkt_counter.insert({227, 0});
  node_pkt_counter.insert({226, 0});
  node_pkt_counter.insert({225, 0});
  node_pkt_counter.insert({224, 0});
  node_pkt_counter.insert({223, 0});
  node_pkt_counter.insert({222, 0});
  node_pkt_counter.insert({221, 0});
  node_pkt_counter.insert({267, 0});
  node_pkt_counter.insert({266, 0});
  node_pkt_counter.insert({220, 0});
  node_pkt_counter.insert({265, 0});
  node_pkt_counter.insert({219, 0});
  node_pkt_counter.insert({218, 0});
  node_pkt_counter.insert({217, 0});
  node_pkt_counter.insert({216, 0});
  node_pkt_counter.insert({215, 0});
  node_pkt_counter.insert({214, 0});
  node_pkt_counter.insert({213, 0});
  node_pkt_counter.insert({264, 0});
  node_pkt_counter.insert({263, 0});
  node_pkt_counter.insert({212, 0});
  node_pkt_counter.insert({262, 0});
  node_pkt_counter.insert({211, 0});
  node_pkt_counter.insert({210, 0});
  node_pkt_counter.insert({209, 0});
  node_pkt_counter.insert({208, 0});
  node_pkt_counter.insert({207, 0});
  node_pkt_counter.insert({206, 0});
  node_pkt_counter.insert({205, 0});
  node_pkt_counter.insert({261, 0});
  node_pkt_counter.insert({260, 0});
  node_pkt_counter.insert({204, 0});
  node_pkt_counter.insert({259, 0});
  node_pkt_counter.insert({203, 0});
  node_pkt_counter.insert({202, 0});
  node_pkt_counter.insert({201, 0});
  node_pkt_counter.insert({200, 0});
  node_pkt_counter.insert({199, 0});
  node_pkt_counter.insert({198, 0});
  node_pkt_counter.insert({197, 0});
  node_pkt_counter.insert({258, 0});
  node_pkt_counter.insert({257, 0});
  node_pkt_counter.insert({196, 0});
  node_pkt_counter.insert({256, 0});
  node_pkt_counter.insert({195, 0});
  node_pkt_counter.insert({194, 0});
  node_pkt_counter.insert({193, 0});
  node_pkt_counter.insert({192, 0});
  node_pkt_counter.insert({191, 0});
  node_pkt_counter.insert({190, 0});
  node_pkt_counter.insert({189, 0});
  node_pkt_counter.insert({255, 0});
  node_pkt_counter.insert({254, 0});
  node_pkt_counter.insert({188, 0});
  node_pkt_counter.insert({253, 0});
  node_pkt_counter.insert({187, 0});
  node_pkt_counter.insert({186, 0});
  node_pkt_counter.insert({185, 0});
  node_pkt_counter.insert({184, 0});
  node_pkt_counter.insert({183, 0});
  node_pkt_counter.insert({182, 0});
  node_pkt_counter.insert({181, 0});
  node_pkt_counter.insert({252, 0});
  node_pkt_counter.insert({251, 0});
  node_pkt_counter.insert({180, 0});
  node_pkt_counter.insert({250, 0});
  node_pkt_counter.insert({179, 0});
  node_pkt_counter.insert({178, 0});
  node_pkt_counter.insert({177, 0});
  node_pkt_counter.insert({249, 0});
  node_pkt_counter.insert({176, 0});
  node_pkt_counter.insert({175, 0});
  node_pkt_counter.insert({174, 0});
  node_pkt_counter.insert({173, 0});
  node_pkt_counter.insert({172, 0});
  node_pkt_counter.insert({171, 0});
  node_pkt_counter.insert({170, 0});
  node_pkt_counter.insert({248, 0});
  node_pkt_counter.insert({169, 0});
  node_pkt_counter.insert({168, 0});
  node_pkt_counter.insert({167, 0});
  node_pkt_counter.insert({166, 0});
  node_pkt_counter.insert({165, 0});
  node_pkt_counter.insert({164, 0});
  node_pkt_counter.insert({163, 0});
  node_pkt_counter.insert({162, 0});
  node_pkt_counter.insert({161, 0});
  node_pkt_counter.insert({160, 0});
  node_pkt_counter.insert({159, 0});
  node_pkt_counter.insert({158, 0});
  node_pkt_counter.insert({157, 0});
  node_pkt_counter.insert({156, 0});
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
  node_pkt_counter.insert({75, 0});
  node_pkt_counter.insert({74, 0});
  node_pkt_counter.insert({73, 0});
  node_pkt_counter.insert({72, 0});
  node_pkt_counter.insert({71, 0});
  node_pkt_counter.insert({70, 0});
  node_pkt_counter.insert({68, 0});
  node_pkt_counter.insert({67, 0});
  node_pkt_counter.insert({66, 0});
  node_pkt_counter.insert({65, 0});
  node_pkt_counter.insert({64, 0});
  node_pkt_counter.insert({63, 0});
  node_pkt_counter.insert({62, 0});
  node_pkt_counter.insert({61, 0});
  node_pkt_counter.insert({60, 0});
  node_pkt_counter.insert({59, 0});
  node_pkt_counter.insert({43, 0});
  node_pkt_counter.insert({69, 0});
  node_pkt_counter.insert({246, 0});
  node_pkt_counter.insert({119, 0});
  node_pkt_counter.insert({42, 0});
  node_pkt_counter.insert({41, 0});
  node_pkt_counter.insert({40, 0});
  node_pkt_counter.insert({39, 0});
  node_pkt_counter.insert({38, 0});
  node_pkt_counter.insert({37, 0});
  node_pkt_counter.insert({36, 0});
  node_pkt_counter.insert({35, 0});
  node_pkt_counter.insert({34, 0});
  node_pkt_counter.insert({33, 0});
  node_pkt_counter.insert({32, 0});
  node_pkt_counter.insert({31, 0});
  node_pkt_counter.insert({44, 0});
  node_pkt_counter.insert({45, 0});
  node_pkt_counter.insert({46, 0});
  node_pkt_counter.insert({47, 0});
  node_pkt_counter.insert({48, 0});
  node_pkt_counter.insert({49, 0});
  node_pkt_counter.insert({50, 0});
  node_pkt_counter.insert({51, 0});
  node_pkt_counter.insert({52, 0});
  node_pkt_counter.insert({53, 0});
  node_pkt_counter.insert({54, 0});
  node_pkt_counter.insert({55, 0});
  node_pkt_counter.insert({56, 0});
  node_pkt_counter.insert({57, 0});
  node_pkt_counter.insert({58, 0});
  node_pkt_counter.insert({89, 0});
  node_pkt_counter.insert({90, 0});
  node_pkt_counter.insert({91, 0});
  node_pkt_counter.insert({92, 0});
  node_pkt_counter.insert({93, 0});
  node_pkt_counter.insert({94, 0});
  node_pkt_counter.insert({95, 0});
  node_pkt_counter.insert({96, 0});
  node_pkt_counter.insert({97, 0});
  node_pkt_counter.insert({247, 0});
  node_pkt_counter.insert({120, 0});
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
  node_pkt_counter.insert({121, 0});
  node_pkt_counter.insert({122, 0});
  node_pkt_counter.insert({123, 0});
  node_pkt_counter.insert({124, 0});
  node_pkt_counter.insert({125, 0});
  node_pkt_counter.insert({126, 0});
  node_pkt_counter.insert({127, 0});
  node_pkt_counter.insert({128, 0});
  node_pkt_counter.insert({129, 0});
  node_pkt_counter.insert({130, 0});
  node_pkt_counter.insert({131, 0});
  node_pkt_counter.insert({132, 0});
  node_pkt_counter.insert({133, 0});
  node_pkt_counter.insert({134, 0});
  node_pkt_counter.insert({135, 0});
  node_pkt_counter.insert({136, 0});
  node_pkt_counter.insert({137, 0});
  node_pkt_counter.insert({138, 0});
  node_pkt_counter.insert({139, 0});
  node_pkt_counter.insert({140, 0});
  node_pkt_counter.insert({141, 0});
  node_pkt_counter.insert({142, 0});
  node_pkt_counter.insert({143, 0});
  node_pkt_counter.insert({144, 0});
  node_pkt_counter.insert({145, 0});
  node_pkt_counter.insert({146, 0});
  node_pkt_counter.insert({147, 0});
  node_pkt_counter.insert({148, 0});
  node_pkt_counter.insert({149, 0});
  node_pkt_counter.insert({150, 0});
  node_pkt_counter.insert({151, 0});
  node_pkt_counter.insert({152, 0});
  node_pkt_counter.insert({153, 0});
  node_pkt_counter.insert({154, 0});
  node_pkt_counter.insert({155, 0});
  return true;
}


int nf_process(uint16_t device, uint8_t *buffer, uint16_t packet_length, time_ns_t now) {
  // BDDNode 31
  inc_path_counter(31);
  uint8_t* hdr;
  packet_borrow_next_chunk(buffer, 14, (void**)&hdr);
  // BDDNode 32
  inc_path_counter(32);
  if (((8) == (*(uint16_t*)(uint16_t*)(hdr+12))) & ((20ULL) <= ((uint16_t)((uint32_t)((4294967282) + ((uint16_t)(packet_length & 65535))))))) {
    // BDDNode 33
    inc_path_counter(33);
    uint8_t* hdr2;
    packet_borrow_next_chunk(buffer, 20, (void**)&hdr2);
    // BDDNode 34
    inc_path_counter(34);
    if ((((6) != (*(hdr2+9))) & ((17) != (*(hdr2+9)))) | (((uint32_t)((4294967262) + ((uint16_t)(packet_length & 65535)))) < (4ULL))) {
      // BDDNode 35
      inc_path_counter(35);
      packet_return_chunk(buffer, hdr2);
      // BDDNode 36
      inc_path_counter(36);
      packet_return_chunk(buffer, hdr);
      // BDDNode 37
      inc_path_counter(37);
      forwarding_stats_per_route_op[37].inc_drop();
      return DROP;
    } else {
      // BDDNode 38
      inc_path_counter(38);
      uint8_t* hdr3;
      packet_borrow_next_chunk(buffer, 4, (void**)&hdr3);
      // BDDNode 39
      inc_path_counter(39);
      uint8_t key[13];
      key[0] = *(hdr2+12);
      key[1] = *(hdr2+13);
      key[2] = *(hdr2+14);
      key[3] = *(hdr2+15);
      key[4] = *(hdr2+16);
      key[5] = *(hdr2+17);
      key[6] = *(hdr2+18);
      key[7] = *(hdr2+19);
      key[8] = *(hdr3+0);
      key[9] = *(hdr3+1);
      key[10] = *(hdr3+2);
      key[11] = *(hdr3+3);
      key[12] = *(hdr2+9);
      int cached_value;
      int cache_hit = cache_get(cache, key, &cached_value);
      // BDDNode 40
      inc_path_counter(40);
      if ((0) == (cache_hit)) {
        // BDDNode 41
        inc_path_counter(41);
        const struct symmetric_pair hash_pairs[] = {{0, 4, 4}, {8, 10, 2}};
        uint32_t hash = hash_obj_symmetric(key, 13, hash_pairs, 2);
        // BDDNode 42
        inc_path_counter(42);
        uint8_t* vector_cell = 0;
        vector_borrow(vector, (hash) & (65535), (void**)&vector_cell);
        uint32_t vector_value_out = *(uint32_t*)vector_cell;
        // BDDNode 43
        inc_path_counter(43);
        if ((vector_value_out) != (hash)) {
          // BDDNode 44
          inc_path_counter(44);
          if (((17) == (*(key+12))) & ((4ULL) <= ((uint32_t)((4294967262) + ((uint16_t)(packet_length & 65535)))))) {
            // BDDNode 45
            inc_path_counter(45);
            if ((4ULL) <= ((uint32_t)((4294967258) + ((uint16_t)(packet_length & 65535))))) {
              // BDDNode 46
              inc_path_counter(46);
              uint8_t* hdr4;
              packet_borrow_next_chunk(buffer, 4, (void**)&hdr4);
              // BDDNode 47
              inc_path_counter(47);
              uint8_t features[28];
              features[0] = *(key+12);
              features[1] = (uint32_t)((uint8_t)(*(key+12))>>8);
              features[2] = (uint32_t)((uint8_t)(*(key+12))>>16);
              features[3] = (uint32_t)((uint8_t)(*(key+12))>>24);
              features[4] = *(hdr2+3);
              features[5] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))>>8);
              features[6] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))>>16);
              features[7] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))>>24);
              features[8] = *(hdr2+1);
              features[9] = (uint32_t)((uint8_t)(*(hdr2+1))>>8);
              features[10] = (uint32_t)((uint8_t)(*(hdr2+1))>>16);
              features[11] = (uint32_t)((uint8_t)(*(hdr2+1))>>24);
              features[12] = *(hdr2+8);
              features[13] = (uint32_t)((uint8_t)(*(hdr2+8))>>8);
              features[14] = (uint32_t)((uint8_t)(*(hdr2+8))>>16);
              features[15] = (uint32_t)((uint8_t)(*(hdr2+8))>>24);
              features[16] = 0;
              features[17] = 0;
              features[18] = 0;
              features[19] = 0;
              features[20] = 0;
              features[21] = 0;
              features[22] = 0;
              features[23] = 0;
              features[24] = *(hdr4+1);
              features[25] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr4+0)) << 8 | (uint16_t)(*(hdr4+1))))>>8);
              features[26] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr4+0)) << 8 | (uint16_t)(*(hdr4+1))))>>16);
              features[27] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr4+0)) << 8 | (uint16_t)(*(hdr4+1))))>>24);
              int prediction = decision_tree_predict(decision_tree, (const uint32_t *)features);
              // BDDNode 48
              inc_path_counter(48);
              int prediction2 = decision_tree_predict(decision_tree2, (const uint32_t *)features);
              // BDDNode 49
              inc_path_counter(49);
              uint8_t* vector_cell2 = 0;
              vector_borrow(vector2, (hash) & (65535), (void**)&vector_cell2);
              uint8_t vector_value_out2 = *(uint8_t*)vector_cell2;
              // BDDNode 50
              inc_path_counter(50);
              uint8_t* vector_cell3 = 0;
              vector_borrow(vector3, (hash) & (65535), (void**)&vector_cell3);
              uint32_t vector_value_out3 = *(uint32_t*)vector_cell3;
              // BDDNode 246
              inc_path_counter(246);
              uint64_t unrolled = (now) >> (10ULL);
              // BDDNode 51
              inc_path_counter(51);
              if (((prediction) <= (50)) | ((((uint8_t)(vector_value_out2)) <= (50)) & (((unrolled & 4294967295) - (vector_value_out3)) < (250000)))) {
                // BDDNode 52
                inc_path_counter(52);
                // BDDNode 53
                inc_path_counter(53);
                // BDDNode 54
                inc_path_counter(54);
                // BDDNode 55
                inc_path_counter(55);
                packet_return_chunk(buffer, hdr4);
                // BDDNode 56
                inc_path_counter(56);
                packet_return_chunk(buffer, hdr3);
                // BDDNode 57
                inc_path_counter(57);
                hdr2[8] = prediction2 & 255;
                packet_return_chunk(buffer, hdr2);
                // BDDNode 58
                inc_path_counter(58);
                packet_return_chunk(buffer, hdr);
                // BDDNode 59
                inc_path_counter(59);
                forwarding_stats_per_route_op[59].inc_fwd(device & 65535);
                return device & 65535;
              } else {
                // BDDNode 60
                inc_path_counter(60);
                uint8_t* vector_cell4 = 0;
                vector_borrow(vector4, (hash) & (65535), (void**)&vector_cell4);
                uint16_t vector_value_out4 = *(uint16_t*)vector_cell4;
                // BDDNode 61
                inc_path_counter(61);
                *(uint16_t*)vector_cell4 = 1;
                // BDDNode 62
                inc_path_counter(62);
                uint8_t* vector_cell5 = 0;
                vector_borrow(vector5, (hash) & (65535), (void**)&vector_cell5);
                uint32_t vector_value_out5 = *(uint32_t*)vector_cell5;
                // BDDNode 63
                inc_path_counter(63);
                uint32_t features_slice = *(uint32_t*)(features+4);
                memcpy((void*)vector_cell5, (void*)&features_slice, 4);
                // BDDNode 64
                inc_path_counter(64);
                uint8_t* vector_cell6 = 0;
                vector_borrow(vector6, (hash) & (65535), (void**)&vector_cell6);
                uint16_t vector_value_out6 = *(uint16_t*)vector_cell6;
                // BDDNode 65
                inc_path_counter(65);
                uint16_t features_slice_slice = features_slice & 65535;
                memcpy((void*)vector_cell6, (void*)&features_slice_slice, 2);
                // BDDNode 66
                inc_path_counter(66);
                uint8_t* vector_cell7 = 0;
                vector_borrow(vector7, (hash) & (65535), (void**)&vector_cell7);
                uint16_t vector_value_out7 = *(uint16_t*)vector_cell7;
                // BDDNode 67
                inc_path_counter(67);
                uint16_t features_slice_slice2 = features_slice & 65535;
                memcpy((void*)vector_cell7, (void*)&features_slice_slice2, 2);
                // BDDNode 68
                inc_path_counter(68);
                uint8_t* vector_cell8 = 0;
                vector_borrow(vector8, (hash) & (65535), (void**)&vector_cell8);
                uint16_t vector_value_out8 = *(uint16_t*)vector_cell8;
                // BDDNode 69
                inc_path_counter(69);
                *(uint16_t*)vector_cell8 = (bool)((3) == (((uint16_t)(features_slice & 65535)) >> (4)));
                // BDDNode 70
                inc_path_counter(70);
                uint8_t* vector_cell9 = 0;
                vector_borrow(vector9, (hash) & (65535), (void**)&vector_cell9);
                uint8_t vector_value_out9 = *(uint8_t*)vector_cell9;
                // BDDNode 71
                inc_path_counter(71);
                vector_cell9[0] = (bool)((5) == (((uint16_t)(features_slice & 65535)) >> (4)));
                // BDDNode 72
                inc_path_counter(72);
                uint8_t* vector_cell10 = 0;
                vector_borrow(vector10, (hash) & (65535), (void**)&vector_cell10);
                uint32_t vector_value_out10 = *(uint32_t*)vector_cell10;
                // BDDNode 73
                inc_path_counter(73);
                uint32_t squared = approximate_square(((uint16_t)(features_slice & 65535)) >> (2), 4);
                // BDDNode 74
                inc_path_counter(74);
                memcpy((void*)vector_cell10, (void*)&squared, 4);
                // BDDNode 75
                inc_path_counter(75);
                uint8_t* vector_cell11 = 0;
                vector_borrow(vector11, (hash) & (65535), (void**)&vector_cell11);
                uint32_t vector_value_out11 = *(uint32_t*)vector_cell11;
                // BDDNode 76
                inc_path_counter(76);
                *(uint32_t*)vector_cell11 = 4294967295;
                // BDDNode 77
                inc_path_counter(77);
                uint8_t* vector_cell12 = 0;
                vector_borrow(vector12, (hash) & (65535), (void**)&vector_cell12);
                uint8_t vector_value_out12 = *(uint8_t*)vector_cell12;
                // BDDNode 78
                inc_path_counter(78);
                vector_cell12[0] = 0;
                // BDDNode 79
                inc_path_counter(79);
                memcpy((void*)vector_cell, (void*)&hash, 4);
                // BDDNode 80
                inc_path_counter(80);
                uint8_t prediction2_slice = prediction2 & 255;
                memcpy((void*)vector_cell2, (void*)&prediction2_slice, 1);
                // BDDNode 81
                inc_path_counter(81);
                *(uint32_t*)vector_cell3 = (uint64_t)((now) >> (10ULL));
                // BDDNode 82
                inc_path_counter(82);
                packet_return_chunk(buffer, hdr4);
                // BDDNode 83
                inc_path_counter(83);
                packet_return_chunk(buffer, hdr3);
                // BDDNode 84
                inc_path_counter(84);
                hdr2[8] = prediction2_slice;
                packet_return_chunk(buffer, hdr2);
                // BDDNode 85
                inc_path_counter(85);
                packet_return_chunk(buffer, hdr);
                // BDDNode 86
                inc_path_counter(86);
                forwarding_stats_per_route_op[86].inc_fwd(device & 65535);
                return device & 65535;
              } // ((prediction) <= (50)) | ((((uint8_t)(vector_value_out2)) <= (50)) & (((unrolled & 4294967295) - (vector_value_out3)) < (250000)))
            } else {
              // BDDNode 87
              inc_path_counter(87);
              // BDDNode 88
              inc_path_counter(88);
              packet_return_chunk(buffer, hdr3);
              // BDDNode 89
              inc_path_counter(89);
              packet_return_chunk(buffer, hdr2);
              // BDDNode 90
              inc_path_counter(90);
              packet_return_chunk(buffer, hdr);
              // BDDNode 91
              inc_path_counter(91);
              forwarding_stats_per_route_op[91].inc_drop();
              return DROP;
            } // (4ULL) <= ((uint32_t)((4294967258) + ((uint16_t)(packet_length & 65535))))
          } else {
            // BDDNode 92
            inc_path_counter(92);
            if ((16ULL) <= ((uint32_t)((4294967258) + ((uint16_t)(packet_length & 65535))))) {
              // BDDNode 93
              inc_path_counter(93);
              uint8_t* hdr5;
              packet_borrow_next_chunk(buffer, 16, (void**)&hdr5);
              // BDDNode 94
              inc_path_counter(94);
              uint8_t features2[28];
              features2[0] = *(key+12);
              features2[1] = (uint32_t)((uint8_t)(*(key+12))>>8);
              features2[2] = (uint32_t)((uint8_t)(*(key+12))>>16);
              features2[3] = (uint32_t)((uint8_t)(*(key+12))>>24);
              features2[4] = *(hdr2+3);
              features2[5] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))>>8);
              features2[6] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))>>16);
              features2[7] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))>>24);
              features2[8] = *(hdr2+1);
              features2[9] = (uint32_t)((uint8_t)(*(hdr2+1))>>8);
              features2[10] = (uint32_t)((uint8_t)(*(hdr2+1))>>16);
              features2[11] = (uint32_t)((uint8_t)(*(hdr2+1))>>24);
              features2[12] = *(hdr2+8);
              features2[13] = (uint32_t)((uint8_t)(*(hdr2+8))>>8);
              features2[14] = (uint32_t)((uint8_t)(*(hdr2+8))>>16);
              features2[15] = (uint32_t)((uint8_t)(*(hdr2+8))>>24);
              features2[16] = (uint32_t)(((int32_t)((uint8_t)(*(hdr5+8)))) >> (4));
              features2[17] = (uint32_t)(((int32_t)((uint8_t)(*(hdr5+8)))) >> (4)>>8);
              features2[18] = (uint32_t)(((int32_t)((uint8_t)(*(hdr5+8)))) >> (4)>>16);
              features2[19] = (uint32_t)(((int32_t)((uint8_t)(*(hdr5+8)))) >> (4)>>24);
              features2[20] = *(hdr5+11);
              features2[21] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr5+10)) << 8 | (uint16_t)(*(hdr5+11))))>>8);
              features2[22] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr5+10)) << 8 | (uint16_t)(*(hdr5+11))))>>16);
              features2[23] = (uint32_t)((uint16_t)(((uint16_t)(*(hdr5+10)) << 8 | (uint16_t)(*(hdr5+11))))>>24);
              features2[24] = 0;
              features2[25] = 0;
              features2[26] = 0;
              features2[27] = 0;
              int prediction3 = decision_tree_predict(decision_tree, (const uint32_t *)features2);
              // BDDNode 95
              inc_path_counter(95);
              int prediction4 = decision_tree_predict(decision_tree2, (const uint32_t *)features2);
              // BDDNode 96
              inc_path_counter(96);
              uint8_t* vector_cell13 = 0;
              vector_borrow(vector2, (hash) & (65535), (void**)&vector_cell13);
              uint8_t vector_value_out13 = *(uint8_t*)vector_cell13;
              // BDDNode 97
              inc_path_counter(97);
              uint8_t* vector_cell14 = 0;
              vector_borrow(vector3, (hash) & (65535), (void**)&vector_cell14);
              uint32_t vector_value_out14 = *(uint32_t*)vector_cell14;
              // BDDNode 247
              inc_path_counter(247);
              uint64_t unrolled2 = (now) >> (10ULL);
              // BDDNode 98
              inc_path_counter(98);
              if (((prediction3) <= (50)) | ((((uint8_t)(vector_value_out13)) <= (50)) & (((unrolled2 & 4294967295) - (vector_value_out14)) < (250000)))) {
                // BDDNode 99
                inc_path_counter(99);
                // BDDNode 100
                inc_path_counter(100);
                // BDDNode 101
                inc_path_counter(101);
                // BDDNode 102
                inc_path_counter(102);
                packet_return_chunk(buffer, hdr5);
                // BDDNode 103
                inc_path_counter(103);
                packet_return_chunk(buffer, hdr3);
                // BDDNode 104
                inc_path_counter(104);
                hdr2[8] = prediction4 & 255;
                packet_return_chunk(buffer, hdr2);
                // BDDNode 105
                inc_path_counter(105);
                packet_return_chunk(buffer, hdr);
                // BDDNode 106
                inc_path_counter(106);
                forwarding_stats_per_route_op[106].inc_fwd(device & 65535);
                return device & 65535;
              } else {
                // BDDNode 107
                inc_path_counter(107);
                uint8_t* vector_cell15 = 0;
                vector_borrow(vector4, (hash) & (65535), (void**)&vector_cell15);
                uint16_t vector_value_out15 = *(uint16_t*)vector_cell15;
                // BDDNode 108
                inc_path_counter(108);
                *(uint16_t*)vector_cell15 = 1;
                // BDDNode 109
                inc_path_counter(109);
                uint8_t* vector_cell16 = 0;
                vector_borrow(vector5, (hash) & (65535), (void**)&vector_cell16);
                uint32_t vector_value_out16 = *(uint32_t*)vector_cell16;
                // BDDNode 110
                inc_path_counter(110);
                uint32_t features2_slice = *(uint32_t*)(features2+4);
                memcpy((void*)vector_cell16, (void*)&features2_slice, 4);
                // BDDNode 111
                inc_path_counter(111);
                uint8_t* vector_cell17 = 0;
                vector_borrow(vector6, (hash) & (65535), (void**)&vector_cell17);
                uint16_t vector_value_out17 = *(uint16_t*)vector_cell17;
                // BDDNode 112
                inc_path_counter(112);
                uint16_t features2_slice_slice = features2_slice & 65535;
                memcpy((void*)vector_cell17, (void*)&features2_slice_slice, 2);
                // BDDNode 113
                inc_path_counter(113);
                uint8_t* vector_cell18 = 0;
                vector_borrow(vector7, (hash) & (65535), (void**)&vector_cell18);
                uint16_t vector_value_out18 = *(uint16_t*)vector_cell18;
                // BDDNode 114
                inc_path_counter(114);
                uint16_t features2_slice_slice2 = features2_slice & 65535;
                memcpy((void*)vector_cell18, (void*)&features2_slice_slice2, 2);
                // BDDNode 115
                inc_path_counter(115);
                uint8_t* vector_cell19 = 0;
                vector_borrow(vector8, (hash) & (65535), (void**)&vector_cell19);
                uint16_t vector_value_out19 = *(uint16_t*)vector_cell19;
                // BDDNode 116
                inc_path_counter(116);
                *(uint16_t*)vector_cell19 = (bool)((3) == (((uint16_t)(features2_slice & 65535)) >> (4)));
                // BDDNode 117
                inc_path_counter(117);
                uint8_t* vector_cell20 = 0;
                vector_borrow(vector9, (hash) & (65535), (void**)&vector_cell20);
                uint8_t vector_value_out20 = *(uint8_t*)vector_cell20;
                // BDDNode 118
                inc_path_counter(118);
                vector_cell20[0] = (bool)((5) == (((uint16_t)(features2_slice & 65535)) >> (4)));
                // BDDNode 119
                inc_path_counter(119);
                uint8_t* vector_cell21 = 0;
                vector_borrow(vector10, (hash) & (65535), (void**)&vector_cell21);
                uint32_t vector_value_out21 = *(uint32_t*)vector_cell21;
                // BDDNode 120
                inc_path_counter(120);
                uint32_t squared2 = approximate_square(((uint16_t)(features2_slice & 65535)) >> (2), 4);
                // BDDNode 121
                inc_path_counter(121);
                memcpy((void*)vector_cell21, (void*)&squared2, 4);
                // BDDNode 122
                inc_path_counter(122);
                uint8_t* vector_cell22 = 0;
                vector_borrow(vector11, (hash) & (65535), (void**)&vector_cell22);
                uint32_t vector_value_out22 = *(uint32_t*)vector_cell22;
                // BDDNode 123
                inc_path_counter(123);
                *(uint32_t*)vector_cell22 = 4294967295;
                // BDDNode 124
                inc_path_counter(124);
                uint8_t* vector_cell23 = 0;
                vector_borrow(vector12, (hash) & (65535), (void**)&vector_cell23);
                uint8_t vector_value_out23 = *(uint8_t*)vector_cell23;
                // BDDNode 125
                inc_path_counter(125);
                vector_cell23[0] = 0;
                // BDDNode 126
                inc_path_counter(126);
                memcpy((void*)vector_cell, (void*)&hash, 4);
                // BDDNode 127
                inc_path_counter(127);
                uint8_t prediction4_slice = prediction4 & 255;
                memcpy((void*)vector_cell13, (void*)&prediction4_slice, 1);
                // BDDNode 128
                inc_path_counter(128);
                *(uint32_t*)vector_cell14 = (uint64_t)((now) >> (10ULL));
                // BDDNode 129
                inc_path_counter(129);
                packet_return_chunk(buffer, hdr5);
                // BDDNode 130
                inc_path_counter(130);
                packet_return_chunk(buffer, hdr3);
                // BDDNode 131
                inc_path_counter(131);
                hdr2[8] = prediction4_slice;
                packet_return_chunk(buffer, hdr2);
                // BDDNode 132
                inc_path_counter(132);
                packet_return_chunk(buffer, hdr);
                // BDDNode 133
                inc_path_counter(133);
                forwarding_stats_per_route_op[133].inc_fwd(device & 65535);
                return device & 65535;
              } // ((prediction3) <= (50)) | ((((uint8_t)(vector_value_out13)) <= (50)) & (((unrolled2 & 4294967295) - (vector_value_out14)) < (250000)))
            } else {
              // BDDNode 134
              inc_path_counter(134);
              // BDDNode 135
              inc_path_counter(135);
              packet_return_chunk(buffer, hdr3);
              // BDDNode 136
              inc_path_counter(136);
              packet_return_chunk(buffer, hdr2);
              // BDDNode 137
              inc_path_counter(137);
              packet_return_chunk(buffer, hdr);
              // BDDNode 138
              inc_path_counter(138);
              forwarding_stats_per_route_op[138].inc_drop();
              return DROP;
            } // (16ULL) <= ((uint32_t)((4294967258) + ((uint16_t)(packet_length & 65535))))
          } // ((17) == (*(key+12))) & ((4ULL) <= ((uint32_t)((4294967262) + ((uint16_t)(packet_length & 65535)))))
        } else {
          // BDDNode 139
          inc_path_counter(139);
          // BDDNode 140
          inc_path_counter(140);
          uint8_t* vector_cell24 = 0;
          vector_borrow(vector3, (hash) & (65535), (void**)&vector_cell24);
          uint32_t vector_value_out24 = *(uint32_t*)vector_cell24;
          // BDDNode 141
          inc_path_counter(141);
          *(uint32_t*)vector_cell24 = (uint64_t)((now) >> (10ULL));
          // BDDNode 142
          inc_path_counter(142);
          uint8_t* vector_cell25 = 0;
          vector_borrow(vector2, (hash) & (65535), (void**)&vector_cell25);
          uint8_t vector_value_out25 = *(uint8_t*)vector_cell25;
          // BDDNode 143
          inc_path_counter(143);
          if ((50) < ((uint8_t)(vector_value_out25))) {
            // BDDNode 144
            inc_path_counter(144);
            uint8_t* vector_cell26 = 0;
            vector_borrow(vector12, (hash) & (65535), (void**)&vector_cell26);
            uint8_t vector_value_out26 = *(uint8_t*)vector_cell26;
            // BDDNode 145
            inc_path_counter(145);
            vector_cell26[0] = 1;
            // BDDNode 146
            inc_path_counter(146);
            if ((0) == (vector_value_out26)) {
              // BDDNode 147
              inc_path_counter(147);
              cache_put(cache, key, (uint8_t)(vector_value_out25));
              // BDDNode 148
              inc_path_counter(148);
              uint8_t key2[13];
              key2[0] = *(key+4);
              key2[1] = *(key+5);
              key2[2] = *(key+6);
              key2[3] = *(key+7);
              key2[4] = *(key+0);
              key2[5] = *(key+1);
              key2[6] = *(key+2);
              key2[7] = *(key+3);
              key2[8] = *(hdr3+2);
              key2[9] = *(hdr3+3);
              key2[10] = *(hdr3+0);
              key2[11] = *(hdr3+1);
              key2[12] = *(key+12);
              cache_put(cache, key2, (uint8_t)(vector_value_out25));
              // BDDNode 149
              inc_path_counter(149);
              // BDDNode 150
              inc_path_counter(150);
              packet_return_chunk(buffer, hdr3);
              // BDDNode 151
              inc_path_counter(151);
              hdr2[8] = vector_value_out25;
              packet_return_chunk(buffer, hdr2);
              // BDDNode 152
              inc_path_counter(152);
              packet_return_chunk(buffer, hdr);
              // BDDNode 153
              inc_path_counter(153);
              forwarding_stats_per_route_op[153].inc_fwd(device & 65535);
              return device & 65535;
            } else {
              // BDDNode 154
              inc_path_counter(154);
              // BDDNode 155
              inc_path_counter(155);
              packet_return_chunk(buffer, hdr3);
              // BDDNode 156
              inc_path_counter(156);
              hdr2[8] = vector_value_out25;
              packet_return_chunk(buffer, hdr2);
              // BDDNode 157
              inc_path_counter(157);
              packet_return_chunk(buffer, hdr);
              // BDDNode 158
              inc_path_counter(158);
              forwarding_stats_per_route_op[158].inc_fwd(device & 65535);
              return device & 65535;
            } // (0) == (vector_value_out26)
          } else {
            // BDDNode 159
            inc_path_counter(159);
            uint8_t* vector_cell27 = 0;
            vector_borrow(vector4, (hash) & (65535), (void**)&vector_cell27);
            uint16_t vector_value_out27 = *(uint16_t*)vector_cell27;
            // BDDNode 160
            inc_path_counter(160);
            *(uint16_t*)vector_cell27 = (uint32_t)(((uint16_t)(vector_value_out27)) + (1));
            // BDDNode 161
            inc_path_counter(161);
            uint8_t* vector_cell28 = 0;
            vector_borrow(vector5, (hash) & (65535), (void**)&vector_cell28);
            uint32_t vector_value_out28 = *(uint32_t*)vector_cell28;
            // BDDNode 162
            inc_path_counter(162);
            *(uint32_t*)vector_cell28 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
            // BDDNode 163
            inc_path_counter(163);
            uint8_t* vector_cell29 = 0;
            vector_borrow(vector6, (hash) & (65535), (void**)&vector_cell29);
            uint16_t vector_value_out29 = *(uint16_t*)vector_cell29;
            // BDDNode 164
            inc_path_counter(164);
            uint32_t minimum = min((uint16_t)(vector_value_out29), (uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
            // BDDNode 165
            inc_path_counter(165);
            uint16_t minimum_slice = minimum & 65535;
            memcpy((void*)vector_cell29, (void*)&minimum_slice, 2);
            // BDDNode 166
            inc_path_counter(166);
            uint8_t* vector_cell30 = 0;
            vector_borrow(vector7, (hash) & (65535), (void**)&vector_cell30);
            uint16_t vector_value_out30 = *(uint16_t*)vector_cell30;
            // BDDNode 167
            inc_path_counter(167);
            uint32_t maximum = max((uint16_t)(vector_value_out30), (uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
            // BDDNode 168
            inc_path_counter(168);
            uint16_t maximum_slice = maximum & 65535;
            memcpy((void*)vector_cell30, (void*)&maximum_slice, 2);
            // BDDNode 169
            inc_path_counter(169);
            uint8_t* vector_cell31 = 0;
            vector_borrow(vector8, (hash) & (65535), (void**)&vector_cell31);
            uint16_t vector_value_out31 = *(uint16_t*)vector_cell31;
            // BDDNode 248
            inc_path_counter(248);
            uint32_t unrolled3 = ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))) >> (4);
            // BDDNode 170
            inc_path_counter(170);
            *(uint16_t*)vector_cell31 = (uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3))));
            // BDDNode 171
            inc_path_counter(171);
            uint8_t* vector_cell32 = 0;
            vector_borrow(vector9, (hash) & (65535), (void**)&vector_cell32);
            uint8_t vector_value_out32 = *(uint8_t*)vector_cell32;
            // BDDNode 172
            inc_path_counter(172);
            vector_cell32[0] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
            // BDDNode 173
            inc_path_counter(173);
            uint8_t* vector_cell33 = 0;
            vector_borrow(vector10, (hash) & (65535), (void**)&vector_cell33);
            uint32_t vector_value_out33 = *(uint32_t*)vector_cell33;
            // BDDNode 174
            inc_path_counter(174);
            uint32_t squared3 = approximate_square(((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3))))) >> (2), 4);
            // BDDNode 175
            inc_path_counter(175);
            *(uint32_t*)vector_cell33 = (vector_value_out33) + (squared3);
            // BDDNode 176
            inc_path_counter(176);
            uint8_t* vector_cell34 = 0;
            vector_borrow(vector11, (hash) & (65535), (void**)&vector_cell34);
            uint32_t vector_value_out34 = *(uint32_t*)vector_cell34;
            // BDDNode 249
            inc_path_counter(249);
            uint64_t unrolled4 = (now) >> (10ULL);
            // BDDNode 177
            inc_path_counter(177);
            uint32_t minimum2 = min(vector_value_out34, (unrolled4 & 4294967295) - (vector_value_out24));
            // BDDNode 178
            inc_path_counter(178);
            memcpy((void*)vector_cell34, (void*)&minimum2, 4);
            // BDDNode 179
            inc_path_counter(179);
            if ((2) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
              // BDDNode 250
              inc_path_counter(250);
              uint32_t unrolled5 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
              // BDDNode 180
              inc_path_counter(180);
              uint32_t squared4 = approximate_square((unrolled5) >> (1), 4);
              // BDDNode 251
              inc_path_counter(251);
              uint32_t unrolled6 = (vector_value_out33) + (squared3);
              // BDDNode 252
              inc_path_counter(252);
              uint32_t unrolled7 = (unrolled6) << (3);
              // BDDNode 181
              inc_path_counter(181);
              uint8_t features3[28];
              features3[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
              features3[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
              features3[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
              features3[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
              features3[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
              features3[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
              features3[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
              features3[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
              features3[8] = (uint32_t)((unrolled5) >> (1));
              features3[9] = (uint32_t)((unrolled5) >> (1)>>8);
              features3[10] = (uint32_t)((unrolled5) >> (1)>>16);
              features3[11] = (uint32_t)((unrolled5) >> (1)>>24);
              features3[12] = maximum & 255;
              features3[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
              features3[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
              features3[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
              features3[16] = minimum & 255;
              features3[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
              features3[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
              features3[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
              features3[20] = minimum2 & 255;
              features3[21] = (minimum2>>8) & 255;
              features3[22] = (minimum2>>16) & 255;
              features3[23] = (minimum2>>24) & 255;
              features3[24] = (uint32_t)((unrolled7) - (squared4));
              features3[25] = (uint32_t)((unrolled7) - (squared4)>>8);
              features3[26] = (uint32_t)((unrolled7) - (squared4)>>16);
              features3[27] = (uint32_t)((unrolled7) - (squared4)>>24);
              int prediction5 = decision_tree_predict(decision_tree3, (const uint32_t *)features3);
              // BDDNode 182
              inc_path_counter(182);
              uint8_t prediction5_slice = prediction5 & 255;
              memcpy((void*)vector_cell25, (void*)&prediction5_slice, 1);
              // BDDNode 183
              inc_path_counter(183);
              packet_return_chunk(buffer, hdr3);
              // BDDNode 184
              inc_path_counter(184);
              hdr2[8] = prediction5 & 255;
              packet_return_chunk(buffer, hdr2);
              // BDDNode 185
              inc_path_counter(185);
              packet_return_chunk(buffer, hdr);
              // BDDNode 186
              inc_path_counter(186);
              forwarding_stats_per_route_op[186].inc_fwd(device & 65535);
              return device & 65535;
            } else {
              // BDDNode 187
              inc_path_counter(187);
              if ((4) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
                // BDDNode 253
                inc_path_counter(253);
                uint32_t unrolled8 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
                // BDDNode 188
                inc_path_counter(188);
                uint32_t squared5 = approximate_square((unrolled8) >> (2), 4);
                // BDDNode 254
                inc_path_counter(254);
                uint32_t unrolled9 = (vector_value_out33) + (squared3);
                // BDDNode 255
                inc_path_counter(255);
                uint32_t unrolled10 = (unrolled9) << (2);
                // BDDNode 189
                inc_path_counter(189);
                uint8_t features4[28];
                features4[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
                features4[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
                features4[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
                features4[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
                features4[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
                features4[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
                features4[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
                features4[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
                features4[8] = (uint32_t)((unrolled8) >> (2));
                features4[9] = (uint32_t)((unrolled8) >> (2)>>8);
                features4[10] = (uint32_t)((unrolled8) >> (2)>>16);
                features4[11] = (uint32_t)((unrolled8) >> (2)>>24);
                features4[12] = maximum & 255;
                features4[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
                features4[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
                features4[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
                features4[16] = minimum & 255;
                features4[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
                features4[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
                features4[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
                features4[20] = minimum2 & 255;
                features4[21] = (minimum2>>8) & 255;
                features4[22] = (minimum2>>16) & 255;
                features4[23] = (minimum2>>24) & 255;
                features4[24] = (uint32_t)((unrolled10) - (squared5));
                features4[25] = (uint32_t)((unrolled10) - (squared5)>>8);
                features4[26] = (uint32_t)((unrolled10) - (squared5)>>16);
                features4[27] = (uint32_t)((unrolled10) - (squared5)>>24);
                int prediction6 = decision_tree_predict(decision_tree4, (const uint32_t *)features4);
                // BDDNode 190
                inc_path_counter(190);
                uint8_t prediction6_slice = prediction6 & 255;
                memcpy((void*)vector_cell25, (void*)&prediction6_slice, 1);
                // BDDNode 191
                inc_path_counter(191);
                packet_return_chunk(buffer, hdr3);
                // BDDNode 192
                inc_path_counter(192);
                hdr2[8] = prediction6 & 255;
                packet_return_chunk(buffer, hdr2);
                // BDDNode 193
                inc_path_counter(193);
                packet_return_chunk(buffer, hdr);
                // BDDNode 194
                inc_path_counter(194);
                forwarding_stats_per_route_op[194].inc_fwd(device & 65535);
                return device & 65535;
              } else {
                // BDDNode 195
                inc_path_counter(195);
                if ((8) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
                  // BDDNode 256
                  inc_path_counter(256);
                  uint32_t unrolled11 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
                  // BDDNode 196
                  inc_path_counter(196);
                  uint32_t squared6 = approximate_square((unrolled11) >> (3), 4);
                  // BDDNode 257
                  inc_path_counter(257);
                  uint32_t unrolled12 = (vector_value_out33) + (squared3);
                  // BDDNode 258
                  inc_path_counter(258);
                  uint32_t unrolled13 = (unrolled12) << (1);
                  // BDDNode 197
                  inc_path_counter(197);
                  uint8_t features5[28];
                  features5[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
                  features5[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
                  features5[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
                  features5[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
                  features5[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
                  features5[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
                  features5[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
                  features5[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
                  features5[8] = (uint32_t)((unrolled11) >> (3));
                  features5[9] = (uint32_t)((unrolled11) >> (3)>>8);
                  features5[10] = (uint32_t)((unrolled11) >> (3)>>16);
                  features5[11] = (uint32_t)((unrolled11) >> (3)>>24);
                  features5[12] = maximum & 255;
                  features5[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
                  features5[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
                  features5[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
                  features5[16] = minimum & 255;
                  features5[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
                  features5[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
                  features5[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
                  features5[20] = minimum2 & 255;
                  features5[21] = (minimum2>>8) & 255;
                  features5[22] = (minimum2>>16) & 255;
                  features5[23] = (minimum2>>24) & 255;
                  features5[24] = (uint32_t)((unrolled13) - (squared6));
                  features5[25] = (uint32_t)((unrolled13) - (squared6)>>8);
                  features5[26] = (uint32_t)((unrolled13) - (squared6)>>16);
                  features5[27] = (uint32_t)((unrolled13) - (squared6)>>24);
                  int prediction7 = decision_tree_predict(decision_tree5, (const uint32_t *)features5);
                  // BDDNode 198
                  inc_path_counter(198);
                  uint8_t prediction7_slice = prediction7 & 255;
                  memcpy((void*)vector_cell25, (void*)&prediction7_slice, 1);
                  // BDDNode 199
                  inc_path_counter(199);
                  packet_return_chunk(buffer, hdr3);
                  // BDDNode 200
                  inc_path_counter(200);
                  hdr2[8] = prediction7 & 255;
                  packet_return_chunk(buffer, hdr2);
                  // BDDNode 201
                  inc_path_counter(201);
                  packet_return_chunk(buffer, hdr);
                  // BDDNode 202
                  inc_path_counter(202);
                  forwarding_stats_per_route_op[202].inc_fwd(device & 65535);
                  return device & 65535;
                } else {
                  // BDDNode 203
                  inc_path_counter(203);
                  if ((32) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
                    // BDDNode 259
                    inc_path_counter(259);
                    uint32_t unrolled14 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
                    // BDDNode 204
                    inc_path_counter(204);
                    uint32_t squared7 = approximate_square((unrolled14) >> (5), 4);
                    // BDDNode 260
                    inc_path_counter(260);
                    uint32_t unrolled15 = (vector_value_out33) + (squared3);
                    // BDDNode 261
                    inc_path_counter(261);
                    uint32_t unrolled16 = (unrolled15) >> (1);
                    // BDDNode 205
                    inc_path_counter(205);
                    uint8_t features6[28];
                    features6[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
                    features6[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
                    features6[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
                    features6[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
                    features6[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
                    features6[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
                    features6[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
                    features6[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
                    features6[8] = (uint32_t)((unrolled14) >> (5));
                    features6[9] = (uint32_t)((unrolled14) >> (5)>>8);
                    features6[10] = (uint32_t)((unrolled14) >> (5)>>16);
                    features6[11] = (uint32_t)((unrolled14) >> (5)>>24);
                    features6[12] = maximum & 255;
                    features6[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
                    features6[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
                    features6[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
                    features6[16] = minimum & 255;
                    features6[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
                    features6[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
                    features6[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
                    features6[20] = minimum2 & 255;
                    features6[21] = (minimum2>>8) & 255;
                    features6[22] = (minimum2>>16) & 255;
                    features6[23] = (minimum2>>24) & 255;
                    features6[24] = (uint32_t)((unrolled16) - (squared7));
                    features6[25] = (uint32_t)((unrolled16) - (squared7)>>8);
                    features6[26] = (uint32_t)((unrolled16) - (squared7)>>16);
                    features6[27] = (uint32_t)((unrolled16) - (squared7)>>24);
                    int prediction8 = decision_tree_predict(decision_tree6, (const uint32_t *)features6);
                    // BDDNode 206
                    inc_path_counter(206);
                    uint8_t prediction8_slice = prediction8 & 255;
                    memcpy((void*)vector_cell25, (void*)&prediction8_slice, 1);
                    // BDDNode 207
                    inc_path_counter(207);
                    packet_return_chunk(buffer, hdr3);
                    // BDDNode 208
                    inc_path_counter(208);
                    hdr2[8] = prediction8 & 255;
                    packet_return_chunk(buffer, hdr2);
                    // BDDNode 209
                    inc_path_counter(209);
                    packet_return_chunk(buffer, hdr);
                    // BDDNode 210
                    inc_path_counter(210);
                    forwarding_stats_per_route_op[210].inc_fwd(device & 65535);
                    return device & 65535;
                  } else {
                    // BDDNode 211
                    inc_path_counter(211);
                    if ((256) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
                      // BDDNode 262
                      inc_path_counter(262);
                      uint32_t unrolled17 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
                      // BDDNode 212
                      inc_path_counter(212);
                      uint32_t squared8 = approximate_square((uint32_t)((unrolled17>>8) & 16777215), 4);
                      // BDDNode 263
                      inc_path_counter(263);
                      uint32_t unrolled18 = (vector_value_out33) + (squared3);
                      // BDDNode 264
                      inc_path_counter(264);
                      uint32_t unrolled19 = (unrolled18) >> (4);
                      // BDDNode 213
                      inc_path_counter(213);
                      uint8_t features7[28];
                      features7[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
                      features7[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
                      features7[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
                      features7[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
                      features7[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
                      features7[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
                      features7[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
                      features7[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
                      features7[8] = (unrolled17>>8) & 255;
                      features7[9] = (uint32_t)((uint32_t)((unrolled17>>8) & 16777215)>>8);
                      features7[10] = (uint32_t)((uint32_t)((unrolled17>>8) & 16777215)>>16);
                      features7[11] = (uint32_t)((uint32_t)((unrolled17>>8) & 16777215)>>24);
                      features7[12] = maximum & 255;
                      features7[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
                      features7[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
                      features7[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
                      features7[16] = minimum & 255;
                      features7[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
                      features7[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
                      features7[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
                      features7[20] = minimum2 & 255;
                      features7[21] = (minimum2>>8) & 255;
                      features7[22] = (minimum2>>16) & 255;
                      features7[23] = (minimum2>>24) & 255;
                      features7[24] = (uint32_t)((unrolled19) - (squared8));
                      features7[25] = (uint32_t)((unrolled19) - (squared8)>>8);
                      features7[26] = (uint32_t)((unrolled19) - (squared8)>>16);
                      features7[27] = (uint32_t)((unrolled19) - (squared8)>>24);
                      int prediction9 = decision_tree_predict(decision_tree7, (const uint32_t *)features7);
                      // BDDNode 214
                      inc_path_counter(214);
                      uint8_t prediction9_slice = prediction9 & 255;
                      memcpy((void*)vector_cell25, (void*)&prediction9_slice, 1);
                      // BDDNode 215
                      inc_path_counter(215);
                      packet_return_chunk(buffer, hdr3);
                      // BDDNode 216
                      inc_path_counter(216);
                      hdr2[8] = prediction9 & 255;
                      packet_return_chunk(buffer, hdr2);
                      // BDDNode 217
                      inc_path_counter(217);
                      packet_return_chunk(buffer, hdr);
                      // BDDNode 218
                      inc_path_counter(218);
                      forwarding_stats_per_route_op[218].inc_fwd(device & 65535);
                      return device & 65535;
                    } else {
                      // BDDNode 219
                      inc_path_counter(219);
                      if ((512) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
                        // BDDNode 265
                        inc_path_counter(265);
                        uint32_t unrolled20 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
                        // BDDNode 220
                        inc_path_counter(220);
                        uint32_t squared9 = approximate_square((unrolled20) >> (9), 4);
                        // BDDNode 266
                        inc_path_counter(266);
                        uint32_t unrolled21 = (vector_value_out33) + (squared3);
                        // BDDNode 267
                        inc_path_counter(267);
                        uint32_t unrolled22 = (unrolled21) >> (5);
                        // BDDNode 221
                        inc_path_counter(221);
                        uint8_t features8[28];
                        features8[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
                        features8[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
                        features8[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
                        features8[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
                        features8[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
                        features8[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
                        features8[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
                        features8[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
                        features8[8] = (uint32_t)((unrolled20) >> (9));
                        features8[9] = (uint32_t)((unrolled20) >> (9)>>8);
                        features8[10] = (uint32_t)((unrolled20) >> (9)>>16);
                        features8[11] = (uint32_t)((unrolled20) >> (9)>>24);
                        features8[12] = maximum & 255;
                        features8[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
                        features8[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
                        features8[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
                        features8[16] = minimum & 255;
                        features8[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
                        features8[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
                        features8[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
                        features8[20] = minimum2 & 255;
                        features8[21] = (minimum2>>8) & 255;
                        features8[22] = (minimum2>>16) & 255;
                        features8[23] = (minimum2>>24) & 255;
                        features8[24] = (uint32_t)((unrolled22) - (squared9));
                        features8[25] = (uint32_t)((unrolled22) - (squared9)>>8);
                        features8[26] = (uint32_t)((unrolled22) - (squared9)>>16);
                        features8[27] = (uint32_t)((unrolled22) - (squared9)>>24);
                        int prediction10 = decision_tree_predict(decision_tree8, (const uint32_t *)features8);
                        // BDDNode 222
                        inc_path_counter(222);
                        uint8_t prediction10_slice = prediction10 & 255;
                        memcpy((void*)vector_cell25, (void*)&prediction10_slice, 1);
                        // BDDNode 223
                        inc_path_counter(223);
                        packet_return_chunk(buffer, hdr3);
                        // BDDNode 224
                        inc_path_counter(224);
                        hdr2[8] = prediction10 & 255;
                        packet_return_chunk(buffer, hdr2);
                        // BDDNode 225
                        inc_path_counter(225);
                        packet_return_chunk(buffer, hdr);
                        // BDDNode 226
                        inc_path_counter(226);
                        forwarding_stats_per_route_op[226].inc_fwd(device & 65535);
                        return device & 65535;
                      } else {
                        // BDDNode 227
                        inc_path_counter(227);
                        if ((2048) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))) {
                          // BDDNode 268
                          inc_path_counter(268);
                          uint32_t unrolled23 = (vector_value_out28) + ((uint16_t)(((uint16_t)(*(hdr2+2)) << 8 | (uint16_t)(*(hdr2+3)))));
                          // BDDNode 228
                          inc_path_counter(228);
                          uint32_t squared10 = approximate_square((unrolled23) >> (11), 4);
                          // BDDNode 269
                          inc_path_counter(269);
                          uint32_t unrolled24 = (vector_value_out33) + (squared3);
                          // BDDNode 270
                          inc_path_counter(270);
                          uint32_t unrolled25 = (unrolled24) >> (7);
                          // BDDNode 229
                          inc_path_counter(229);
                          uint8_t features9[28];
                          features9[0] = (uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))));
                          features9[1] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>8);
                          features9[2] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>16);
                          features9[3] = (uint32_t)((uint16_t)((uint32_t)(((uint16_t)(vector_value_out31)) + ((bool)((3) == (unrolled3)))))>>24);
                          features9[4] = (uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3))));
                          features9[5] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>8);
                          features9[6] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>16);
                          features9[7] = (uint32_t)((uint8_t)((uint32_t)(((uint8_t)(vector_value_out32)) + ((bool)((5) == (unrolled3)))))>>24);
                          features9[8] = (uint32_t)((unrolled23) >> (11));
                          features9[9] = (uint32_t)((unrolled23) >> (11)>>8);
                          features9[10] = (uint32_t)((unrolled23) >> (11)>>16);
                          features9[11] = (uint32_t)((unrolled23) >> (11)>>24);
                          features9[12] = maximum & 255;
                          features9[13] = (uint32_t)((uint16_t)(maximum & 65535)>>8);
                          features9[14] = (uint32_t)((uint16_t)(maximum & 65535)>>16);
                          features9[15] = (uint32_t)((uint16_t)(maximum & 65535)>>24);
                          features9[16] = minimum & 255;
                          features9[17] = (uint32_t)((uint16_t)(minimum & 65535)>>8);
                          features9[18] = (uint32_t)((uint16_t)(minimum & 65535)>>16);
                          features9[19] = (uint32_t)((uint16_t)(minimum & 65535)>>24);
                          features9[20] = minimum2 & 255;
                          features9[21] = (minimum2>>8) & 255;
                          features9[22] = (minimum2>>16) & 255;
                          features9[23] = (minimum2>>24) & 255;
                          features9[24] = (uint32_t)((unrolled25) - (squared10));
                          features9[25] = (uint32_t)((unrolled25) - (squared10)>>8);
                          features9[26] = (uint32_t)((unrolled25) - (squared10)>>16);
                          features9[27] = (uint32_t)((unrolled25) - (squared10)>>24);
                          int prediction11 = decision_tree_predict(decision_tree9, (const uint32_t *)features9);
                          // BDDNode 230
                          inc_path_counter(230);
                          uint8_t prediction11_slice = prediction11 & 255;
                          memcpy((void*)vector_cell25, (void*)&prediction11_slice, 1);
                          // BDDNode 231
                          inc_path_counter(231);
                          packet_return_chunk(buffer, hdr3);
                          // BDDNode 232
                          inc_path_counter(232);
                          hdr2[8] = prediction11 & 255;
                          packet_return_chunk(buffer, hdr2);
                          // BDDNode 233
                          inc_path_counter(233);
                          packet_return_chunk(buffer, hdr);
                          // BDDNode 234
                          inc_path_counter(234);
                          forwarding_stats_per_route_op[234].inc_fwd(device & 65535);
                          return device & 65535;
                        } else {
                          // BDDNode 235
                          inc_path_counter(235);
                          // BDDNode 236
                          inc_path_counter(236);
                          packet_return_chunk(buffer, hdr3);
                          // BDDNode 237
                          inc_path_counter(237);
                          hdr2[8] = vector_value_out25;
                          packet_return_chunk(buffer, hdr2);
                          // BDDNode 238
                          inc_path_counter(238);
                          packet_return_chunk(buffer, hdr);
                          // BDDNode 239
                          inc_path_counter(239);
                          forwarding_stats_per_route_op[239].inc_fwd(device & 65535);
                          return device & 65535;
                        } // (2048) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
                      } // (512) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
                    } // (256) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
                  } // (32) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
                } // (8) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
              } // (4) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
            } // (2) == ((uint32_t)((1) + ((uint16_t)(vector_value_out27))))
          } // (50) < ((uint8_t)(vector_value_out25))
        } // (vector_value_out) != (hash)
      } else {
        // BDDNode 240
        inc_path_counter(240);
        packet_return_chunk(buffer, hdr3);
        // BDDNode 241
        inc_path_counter(241);
        hdr2[8] = cached_value & 255;
        packet_return_chunk(buffer, hdr2);
        // BDDNode 242
        inc_path_counter(242);
        packet_return_chunk(buffer, hdr);
        // BDDNode 243
        inc_path_counter(243);
        forwarding_stats_per_route_op[243].inc_fwd(device & 65535);
        return device & 65535;
      } // (0) == (cache_hit)
    } // (((6) != (*(hdr2+9))) & ((17) != (*(hdr2+9)))) | (((uint32_t)((4294967262) + ((uint16_t)(packet_length & 65535)))) < (4ULL))
  } else {
    // BDDNode 244
    inc_path_counter(244);
    packet_return_chunk(buffer, hdr);
    // BDDNode 245
    inc_path_counter(245);
    forwarding_stats_per_route_op[245].inc_drop();
    return DROP;
  } // ((8) == (*(uint16_t*)(uint16_t*)(hdr+12))) & ((20ULL) <= ((uint16_t)((uint32_t)((4294967282) + ((uint16_t)(packet_length & 65535))))))
}
