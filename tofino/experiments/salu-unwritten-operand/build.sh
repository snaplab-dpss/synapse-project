#!/bin/bash
# Compiles every variant for Tofino 2 and prints each one's table placement (or its errors).
set -u
cd "$(dirname "$0")"
for variant in ${VARIANTS:-0 1}; do
  work=$(mktemp -d)
  if "$SDE_INSTALL/bin/bf-p4c" --target tofino2 --arch t2na -g --verbose 2 -DVARIANT=$variant -o "$work/build" "$PWD/salu-unwritten-operand.p4" > "$work/out.txt" 2>&1; then
    echo "variant $variant: ok"
    grep -E "^\|" "$work/build/pipe/logs/table_summary.log" | grep -v "^|--" | awk -F'|' 'NR>1{print $2"|"$4}'
  else
    echo "variant $variant: FAILED"; grep -E "error" -A3 "$work/out.txt" | head -20
  fi
  rm -rf "$work"
done
