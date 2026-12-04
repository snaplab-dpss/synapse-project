#pragma once

#include <LibSynapse/Modules/Tofino/DataStructures/Table.h>
#include <LibCore/Types.h>

#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace LibSynapse {
namespace Tofino {

// Const-entry generators for the compute-lookup tables. Each function's table is
// populated from its own closed-form definition (ctz/ffs/power_of_two) or from
// the values the profiler observed (ln). ctz/ffs use ternary leading-bit patterns;
// power_of_two/ln use exact match.

// count_trailing_zeros: for a value whose lowest set bit is at position k, match
// (2^k &&& 2^(k+1)-1) -> k. (Default/no-match is handled as 0 by the table.)
inline std::vector<table_entry_t> count_trailing_zeros_entries(bits_t in_width) {
  std::vector<table_entry_t> entries;
  for (bits_t k = 0; k < in_width && k < 64; k++) {
    const u64 bit  = 1ull << k;
    const u64 mask = (k == 63) ? ~0ull : ((1ull << (k + 1)) - 1);
    entries.push_back({bit, mask, static_cast<u64>(k)});
  }
  return entries;
}

// approximate_square: the square of the value with all but its `significant_bits` most significant
// bits cleared (libnf's approximate_square), in the value's width. A value short enough to keep
// all its bits is matched exactly; a longer one by its kept bits, whatever the rest.
inline std::vector<table_entry_t> approximate_square_entries(bits_t in_width, u64 significant_bits) {
  std::vector<table_entry_t> entries;
  const u64 all = in_width >= 64 ? ~0ull : ((1ull << in_width) - 1);
  for (bits_t bits = 1; bits <= in_width && bits <= 64; bits++) {
    const bits_t dropped = bits > significant_bits ? bits - significant_bits : 0;
    const bits_t kept    = bits - dropped;
    // The kept bits start with the value's top bit; everything above it is zero.
    for (u64 top = 1ull << (kept - 1); top < (1ull << kept); top++) {
      const u64 value = top << dropped;
      const u64 mask  = all & ~((1ull << dropped) - 1);
      entries.push_back({value, mask, (value * value) & all});
    }
  }
  return entries;
}

// find_first_set_bit: same leading-bit patterns as ctz, but the value is the
// 1-indexed position (k + 1). No match -> 0 (the default action).
inline std::vector<table_entry_t> find_first_set_bit_entries(bits_t in_width) {
  std::vector<table_entry_t> entries;
  for (bits_t k = 0; k < in_width && k < 64; k++) {
    const u64 bit  = 1ull << k;
    const u64 mask = (k == 63) ? ~0ull : ((1ull << (k + 1)) - 1);
    entries.push_back({bit, mask, static_cast<u64>(k) + 1});
  }
  return entries;
}

// power_of_two: exact entry e -> 2^e for every exponent that fits the output.
inline std::vector<table_entry_t> power_of_two_entries(bits_t out_width) {
  std::vector<table_entry_t> entries;
  for (bits_t e = 0; e < out_width && e < 64; e++) {
    entries.push_back({static_cast<u64>(e), ~0ull, 1ull << e});
  }
  return entries;
}

// ln: exact entry x -> round(ln(x) * scale), for each (x, scale) the profiler saw.
// ln: dense exact-match keys 1..n, each mapping x -> (unsigned)(ln(x)*scale), matching
// libnf's ln. x=0 and x>n fall through to the table's default action (0), consistent
// with libnf's ln(0)=0. `n` is chosen by the caller as max(highest profiled x, a floor)
// so the table is never empty and always covers a sane range, even with no profile.
// `scale` is the ln call's compile-time-constant scale argument.
inline std::vector<table_entry_t> ln_entries(u32 n, u32 scale) {
  std::vector<table_entry_t> entries;
  for (u32 x = 1; x <= n; x++) {
    const u64 value = static_cast<u64>(std::log(static_cast<double>(x)) * scale);
    entries.push_back({static_cast<u64>(x), ~0ull, value});
  }
  return entries;
}

} // namespace Tofino
} // namespace LibSynapse
