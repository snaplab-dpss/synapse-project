NF_DEVICES := 32

NF_FILES := horuseye_main.c config.c state.c flow.c holder.c loop.c

# The whitelist of normal bursts, one prefix per line (see config.c). Generated from the rules the
# expert baseline installs: tofino/experts/horuseye/convert_rules.py.
NF_WHITELIST := $(shell cat $(dir $(lastword $(MAKEFILE_LIST)))whitelist.txt)

NF_ARGS := --slots $(or $(SLOTS),65536) \
           --burst-timeout $(or $(BURST_TIMEOUT),1000000) \
           $(foreach n,$(NF_WHITELIST),--normal $(n))

include $(abspath $(dir $(lastword $(MAKEFILE_LIST))))/../Makefile
