#include "config.h"

#include <getopt.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include <rte_byteorder.h>

#include "nf-util.h"
#include "nf-log.h"

const uint32_t DEFAULT_SLOTS         = 65536;
const uint64_t DEFAULT_BURST_TIMEOUT = 1000000; // 1 s

#define PARSE_ERROR(format, ...)                                                                                                            \
  nf_config_usage();                                                                                                                        \
  fprintf(stderr, format, ##__VA_ARGS__);                                                                                                   \
  exit(EXIT_FAILURE);

static bool is_power_of_two(uint32_t x) { return x != 0 && (x & (x - 1)) == 0; }

void nf_config_init(int argc, char **argv) {
  config.slots            = DEFAULT_SLOTS;
  config.burst_timeout    = DEFAULT_BURST_TIMEOUT;
  config.normal.shape     = NULL;
  config.normal.prefixlen = NULL;
  config.normal.n         = 0;

  struct option long_options[] = {{"slots", required_argument, NULL, 's'},
                                  {"burst-timeout", required_argument, NULL, 't'},
                                  {"normal", required_argument, NULL, 'n'},
                                  {NULL, 0, NULL, 0}};

  int opt;
  while ((opt = getopt_long(argc, argv, "s:t:n:", long_options, NULL)) != EOF) {
    switch (opt) {
    case 's':
      config.slots = nf_util_parse_int(optarg, "slots", 10, '\0');
      if (!is_power_of_two(config.slots)) {
        PARSE_ERROR("Slots must be a power of two.\n");
      }
      break;
    case 't':
      config.burst_timeout = nf_util_parse_int(optarg, "burst-timeout", 10, '\0');
      break;
    case 'n': {
      unsigned protocol, packets, bytes, bits;
      if (sscanf(optarg, "%u,%u,%u/%u", &protocol, &packets, &bytes, &bits) != 4 || protocol > UINT8_MAX || packets > UINT8_MAX ||
          bits > SHAPE_LENGTH_BITS) {
        PARSE_ERROR("normal: `%s` is not <protocol>,<packets>,<bytes>/<bits>\n", optarg);
      }

      size_t n                = config.normal.n;
      config.normal.shape     = (struct BurstShape *)realloc(config.normal.shape, (n + 1) * sizeof(struct BurstShape));
      config.normal.prefixlen = (uint8_t *)realloc(config.normal.prefixlen, (n + 1) * sizeof(uint8_t));
      if (config.normal.shape == NULL || config.normal.prefixlen == NULL) {
        PARSE_ERROR("normal: out of memory\n");
      }

      config.normal.shape[n].protocol = (uint8_t)protocol;
      config.normal.shape[n].packets  = rte_cpu_to_be_32(packets);
      config.normal.shape[n].bytes    = rte_cpu_to_be_32(bytes);
      config.normal.prefixlen[n]      = (uint8_t)(SHAPE_BITS_BEFORE_LENGTH + bits);
      config.normal.n                 = n + 1;
      break;
    }
    default:
      PARSE_ERROR("Unknown option %c", opt);
    }
  }

  // Reset getopt
  optind = 1;
}

void nf_config_usage(void) {
  NF_INFO("Usage:\n"
          "[DPDK EAL options] --\n"
          "\t--slots <n>: flow slots per bucket (a power of two), default: %" PRIu32 ".\n"
          "\t--burst-timeout <us>: silence after which a flow's burst is over, default: %" PRIu64 ".\n"
          "\t--normal <protocol>,<packets>,<bytes>/<bits>: a burst of that protocol and packet count is normal\n"
          "\t         if the first <bits> bits of its total length (of 32) are those of <bytes>. Repeatable.\n",
          DEFAULT_SLOTS, DEFAULT_BURST_TIMEOUT);
}

void nf_config_print(void) {
  NF_INFO("\n--- HorusEye Config ---\n");
  NF_INFO("Slots: %" PRIu32, config.slots);
  NF_INFO("Burst timeout: %" PRIu64 " us", config.burst_timeout);
  NF_INFO("Whitelist: %zu prefix(es)", config.normal.n);
  NF_INFO("\n--- ------ ------ ---\n");
}
