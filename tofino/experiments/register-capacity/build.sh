#!/bin/bash
# ./build.sh CELL_BITS [pair] ENTRIES COUNT: does it compile with every register in one stage?
# TARGET=tofino for Tofino 1 (default tofino2).
set -u
cd "$(dirname "$0")"
bits=$1; shift
pair=""; if [ "$1" = pair ]; then pair="-DPAIR"; shift; fi
entries=$1; count=$2
work=$(mktemp -d)
if "$SDE_INSTALL/bin/bf-p4c" --target ${TARGET:-tofino2} --arch $([ "${TARGET:-tofino2}" = tofino ] && echo tna || echo t2na) -g --verbose 2 "-DCELL=bit<$bits>" $([ "$bits" = 1 ] && echo -DSET) $pair -DENTRIES=$entries -DCOUNT=$count -o "$work/build" "$PWD/register-capacity.p4" > "$work/out.txt" 2>&1; then
  stages=$(grep -E "^\|" "$work/build/pipe/logs/table_summary.log" | awk -F'|' '$4 ~ /Ingress.t[0-9]/ {gsub(/ /,"",$2); print $2}' | tail -n $count | tr "\n" " ")
  echo "bits=$bits ${pair:+pair }entries=$entries count=$count: ok, stages $stages"
else
  echo "bits=$bits ${pair:+pair }entries=$entries count=$count: FAILED: $(grep -m1 -i error "$work/out.txt" | cut -c1-160)"
fi
rm -rf "$work"
