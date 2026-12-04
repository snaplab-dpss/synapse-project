#!/bin/bash
# Runs the toy on the Tofino 2 model (inside the SDE container, as root for the veths):
#   ./build.sh            as bf-p4c compiles it by default
#   ./build.sh --fmd      with every stage match-dependent (-Xp4c=--force-match-dependency)
set -euo pipefail
cd "$(dirname "$0")"
if [ "${1:-}" = "--fmd" ]; then
  cp salu-split-shared.p4 salu-split-shared-fmd.p4
  trap 'rm -f salu-split-shared-fmd.p4' EXIT
  P4_COMPILATION_VARS="P4FLAGS=-Xp4c=--force-match-dependency" TOY_PROGRAM=salu-split-shared-fmd python3 run.py salu-split-shared-fmd.p4
else
  python3 run.py salu-split-shared.p4
fi
