#!/bin/bash
# Compiles every toy for Tofino 2 and keeps the resource report (or the compiler's errors).
set -u
cd "$(dirname "$0")"
for program in *.p4; do
  name="${program%.p4}"
  work=$(mktemp -d)
  if "$SDE_INSTALL/bin/bf-p4c" --target tofino2 --arch t2na -g --verbose 2 -o "$work/build" "$PWD/$program" > "$work/out.txt" 2>&1; then
    cp "$work/build/pipe/logs/mau.resources.log" "$name-resources.txt"
    echo "$name: ok"
  else
    grep -E "error" "$work/out.txt" | head -20 > "$name-errors.txt"
    echo "$name: FAILED"; cat "$name-errors.txt"
  fi
  rm -rf "$work"
done
