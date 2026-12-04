#include "config.h"

#include <getopt.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "nf-util.h"
#include "nf-log.h"

const uint32_t DEFAULT_SLOTS          = 65536;
const uint64_t DEFAULT_IDLE_TIMEOUT   = 256000; // 256 ms
const uint32_t DEFAULT_FINISHED_FLOWS = 1500;

#define PARSE_ERROR(format, ...)                                                                                                                     \
  nf_config_usage();                                                                                                                                 \
  fprintf(stderr, format, ##__VA_ARGS__);                                                                                                            \
  exit(EXIT_FAILURE);

static bool is_power_of_two(uint32_t x) { return x != 0 && (x & (x - 1)) == 0; }

// <file>,<capacity>,<bins of feature 0>:<bins of feature 1>:...
static struct model_config parse_model(char *spec) {
  struct model_config model;
  model.file = spec;

  char *capacity = strchr(spec, ',');
  char *bins     = capacity == NULL ? NULL : strchr(capacity + 1, ',');
  if (bins == NULL) {
    PARSE_ERROR("model: expected <file>,<capacity>,<bins>:...:<bins>\n");
  }
  *capacity = '\0';

  model.capacity = nf_util_parse_int(capacity + 1, "model capacity", 10, ',');
  if (model.capacity == 0) {
    PARSE_ERROR("model: the capacity must be strictly positive\n");
  }

  for (int i = 0; i < NUM_MODEL_FEATURES; i++) {
    bool last         = i == NUM_MODEL_FEATURES - 1;
    model.max_bins[i] = nf_util_parse_int(bins + 1, "model bins", 10, last ? '\0' : ':');
    if (model.max_bins[i] == 0) {
      PARSE_ERROR("model: every feature has at least one bin\n");
    }
    bins = last ? NULL : strchr(bins + 1, ':');
    if (!last && bins == NULL) {
      PARSE_ERROR("model: expected the bins of %d features\n", NUM_MODEL_FEATURES);
    }
  }

  return model;
}

void nf_config_init(int argc, char **argv) {
  config.slots                = DEFAULT_SLOTS;
  config.idle_timeout         = DEFAULT_IDLE_TIMEOUT;
  config.finished_flows       = DEFAULT_FINISHED_FLOWS;
  config.flow_size_model.file = NULL;
  config.packet_model.file    = NULL;
  config.flow_models.n        = 0;

  struct option long_options[] = {{"slots", required_argument, NULL, 's'},           {"idle-timeout", required_argument, NULL, 't'},
                                  {"finished-flows", required_argument, NULL, 'n'},

                                  {"flow-size-model", required_argument, NULL, 'l'}, {"packet-model", required_argument, NULL, 'p'},
                                  {"flow-model", required_argument, NULL, 'f'},      {NULL, 0, NULL, 0}};

  int opt;
  while ((opt = getopt_long(argc, argv, "s:t:n:l:p:f:", long_options, NULL)) != EOF) {
    switch (opt) {
    case 's':
      config.slots = nf_util_parse_int(optarg, "slots", 10, '\0');
      if (!is_power_of_two(config.slots)) {
        PARSE_ERROR("Slots must be a power of two.\n");
      }
      break;
    case 't':
      config.idle_timeout = nf_util_parse_int(optarg, "idle-timeout", 10, '\0');
      break;
    case 'n':
      config.finished_flows = nf_util_parse_int(optarg, "finished-flows", 10, '\0');
      if (config.finished_flows == 0) {
        PARSE_ERROR("Finished flows must be strictly positive.\n");
      }
      break;
    case 'l':
      config.flow_size_model = parse_model(optarg);
      break;
    case 'p':
      config.packet_model = parse_model(optarg);
      break;
    case 'f': {
      char *file = strchr(optarg, ',');
      if (file == NULL || config.flow_models.n == MAX_FLOW_MODELS) {
        PARSE_ERROR("flow model: expected <packets>,<model>, at most %d times\n", MAX_FLOW_MODELS);
      }
      uint32_t packets = nf_util_parse_int(optarg, "flow model packets", 10, ',');
      if (!is_power_of_two(packets) || packets < 2) {
        PARSE_ERROR("flow model: the packet count must be a power of two, at least 2\n");
      }
      config.flow_models.packets[config.flow_models.n] = packets;
      config.flow_models.models[config.flow_models.n]  = parse_model(file + 1);
      config.flow_models.n++;
    } break;
    default:
      PARSE_ERROR("Unknown option %c", opt);
    }
  }

  if (config.flow_size_model.file == NULL || config.packet_model.file == NULL) {
    PARSE_ERROR("The flow size model and the packet model are required.\n");
  }

  // Reset getopt
  optind = 1;
}

void nf_config_usage(void) {
  NF_INFO("Usage:\n"
          "[DPDK EAL options] --\n"
          "\t--slots <n>: flow slots (a power of two), default: %" PRIu32 ".\n"
          "\t--idle-timeout <us>: idle time after which a flow's slot can be taken, default: %" PRIu64 ".\n"
          "\t--finished-flows <n>: flows with a final class to remember, default: %" PRIu32 ".\n"
          "\t--flow-size-model <model>: tree telling from a packet whether its flow will be long.\n"
          "\t--packet-model <model>: tree classifying a packet.\n"
          "\t--flow-model <packets>,<model>: tree classifying a flow after that many packets.\n"
          "A <model> is <file>,<capacity>,<bins>:...:<bins>: the tree's file, the nodes it may have and,\n"
          "for each of its %d features, the intervals the feature may be cut into.\n",
          DEFAULT_SLOTS, DEFAULT_IDLE_TIMEOUT, DEFAULT_FINISHED_FLOWS, NUM_MODEL_FEATURES);
}

void nf_config_print(void) {
  NF_INFO("\n--- Traffic Classifier Config ---\n");
  NF_INFO("Slots: %" PRIu32, config.slots);
  NF_INFO("Idle timeout: %" PRIu64 " us", config.idle_timeout);
  NF_INFO("Finished flows: %" PRIu32, config.finished_flows);
  NF_INFO("Flow size model: %s (%" PRIu32 " nodes)", config.flow_size_model.file, config.flow_size_model.capacity);
  NF_INFO("Packet model: %s (%" PRIu32 " nodes)", config.packet_model.file, config.packet_model.capacity);
  for (size_t i = 0; i < config.flow_models.n; i++) {
    NF_INFO("Flow model at %" PRIu32 " packets: %s (%" PRIu32 " nodes)", config.flow_models.packets[i], config.flow_models.models[i].file,
            config.flow_models.models[i].capacity);
  }
  NF_INFO("\n--- ------ ------ ---\n");
}
