NF_DEVICES := 32

NF_FILES := netbeacon_main.c config.c state.c flow.c loop.c

# The trained models, one decision tree per file (see lib/state/decision-tree.h for the format):
# one tells from a packet whether its flow will be long, one classifies a packet, and one per
# inference point classifies a flow from its statistics after that many packets (powers of two).
# The class at the last point is final. Paths are relative to this directory.
#
# A model is <file>,<capacity>,<bins>:...:<bins>: the nodes its tree may have and, per feature, the
# intervals the feature may be cut into. models/sizes.py prints these for a tree file.
NF_FLOW_SIZE_MODEL := models/flow-size.tree,512,2:69:9:42:4:14:7
NF_PACKET_MODEL    := models/packet.tree,1024,2:90:16:48:3:35:68
NF_FLOW_MODELS     := 2,models/flow-2.tree,1024,3:3:48:55:46:72:41 \
                      4,models/flow-4.tree,1024,5:3:68:66:35:49:75 \
                      8,models/flow-8.tree,1024,8:5:61:79:27:67:59 \
                      32,models/flow-32.tree,512,17:4:37:48:14:37:46 \
                      256,models/flow-256.tree,512,17:4:37:22:7:19:27 \
                      512,models/flow-512.tree,256,10:8:14:18:7:15:21 \
                      2048,models/flow-2048.tree,512,31:18:28:16:6:13:29

NF_ARGS := --slots $(or $(SLOTS),65536) \
           --idle-timeout $(or $(IDLE_TIMEOUT),256000) \
           --finished-flows $(or $(FINISHED_FLOWS),1500) \
           --flow-size-model $(NF_FLOW_SIZE_MODEL) \
           --packet-model $(NF_PACKET_MODEL) \
           $(foreach model,$(NF_FLOW_MODELS),--flow-model $(model))

include $(abspath $(dir $(lastword $(MAKEFILE_LIST))))/../Makefile
