#!/bin/bash
# Compile every variant with bf-p4c (SDE container) and print whether it compiled.
cd "$(dirname "$0")"
for v in ${VARIANTS:-1 2 3 4 5}; do
  out=$(mktemp -d)
  if "$SDE_INSTALL/bin/bf-p4c" --target tofino2 --arch t2na -DVARIANT=$v -o "$out" hash-immediate-bits.p4 > "$out/log" 2>&1; then
    echo "variant $v: compiles"
  else
    echo "variant $v: FAILS: $(grep -m1 -A1 'error' "$out/log" | tr '\n' ' ' | cut -c1-220)"
  fi
  rm -rf "$out"
done
