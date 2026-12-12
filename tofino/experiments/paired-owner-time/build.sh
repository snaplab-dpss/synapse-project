#!/bin/bash
# Compiles every variant for Tofino 2 and keeps each one's table placement (or its errors).
set -u
cd "$(dirname "$0")"
for variant in ${VARIANTS:-0 1 2 3 4 5}; do
  work=$(mktemp -d)
  if "$SDE_INSTALL/bin/bf-p4c" --target tofino2 --arch t2na -g --verbose 2 -DVARIANT=$variant -o "$work/build" "$PWD/paired-owner-time.p4" > "$work/out.txt" 2>&1; then
    grep -E "^\|" "$work/build/pipe/logs/table_summary.log" | grep -v "^|--" | awk -F'|' 'NR>1{print $2"|"$4}' > "variant$variant-placement.txt"
    echo "variant $variant: ok"; cat "variant$variant-placement.txt"
  else
    grep -E "error" -A3 "$work/out.txt" | head -20 > "variant$variant-errors.txt"
    echo "variant $variant: FAILED"; cat "variant$variant-errors.txt"
  fi
  rm -rf "$work"
done
