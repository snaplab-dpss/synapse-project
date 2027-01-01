#!/bin/bash

set -euo pipefail

readonly MEMORY_BUDGET_SHARE_PERCENT=75

usage() {
  cat <<USAGE
Usage: with_memory_budget.sh COMMAND [ARG...]

Runs a command, and everything it starts, in a control group that the kernel keeps
under a memory budget. Over the budget, the kernel kills inside the group only.

  COMMAND [ARG...]   The command to run.
  --help             Show this text.

Environment:
  MEMORY_BUDGET_GIB  The budget (default: three quarters of the memory available now).
USAGE
}

print_error() {
  if [ -t 2 ] && [ -z "${NO_COLOR+set}" ]; then
    printf '\033[1;31mERROR:\033[0m %s\n' "$1" >&2
  else
    printf 'ERROR: %s\n' "$1" >&2
  fi
}

if [ $# -eq 0 ]; then
  print_error "no command given"
  usage >&2
  exit 2
fi

if [ "$1" = "--help" ]; then
  usage
  exit 0
fi

available_kib=$(awk '/^MemAvailable:/ {print $2}' /proc/meminfo)
budget_gib=${MEMORY_BUDGET_GIB:-$((available_kib * MEMORY_BUDGET_SHARE_PERCENT / 100 / 1024 / 1024))}

echo "Memory budget: ${budget_gib} GiB" >&2
exec systemd-run --user --scope --quiet --collect --property=MemoryMax="${budget_gib}G" --property=MemorySwapMax=0 -- "$@"
