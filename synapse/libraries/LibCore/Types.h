#pragma once

#include <cstdint>
#include <klee/Expr/Expr.h>

#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>

using u64 = __UINT64_TYPE__;
using u32 = __UINT32_TYPE__;
using u16 = __UINT16_TYPE__;
using u8  = __UINT8_TYPE__;

using i64 = __INT64_TYPE__;
using i32 = __INT32_TYPE__;
using i16 = __INT16_TYPE__;
using i8  = __INT8_TYPE__;

using bits_t      = u32;
using bytes_t     = u32;
using code_path_t = u16;
using addr_t      = u64;

using time_s_t  = i64;
using time_ms_t = i64;
using time_us_t = i64;
using time_ns_t = i64;
using time_ps_t = i64;

using pps_t = u64;
using bps_t = u64;
using Bps_t = u64;

using fpm_t = u64;
using fps_t = u64;

// Must stay well below one packet of a profile (1.7e-9 at 600M packets): hit rates under it are
// snapped to 0, and the perf oracle's final check fails once enough snapped shares add up.
constexpr const double EPSILON = 1e-12;

constexpr const u64 THOUSAND = 1000LLU;
constexpr const u64 MILLION  = THOUSAND * THOUSAND;
constexpr const u64 BILLION  = MILLION * THOUSAND;
constexpr const u64 TRILLION = BILLION * THOUSAND;

#define align_to_byte(B) ((B) % 8 == 0 ? (B) : (B) + 8 - (B) % 8)
#define bswap16(x) __builtin_bswap16(x)
#define bswap32(x) __builtin_bswap32(x)

struct hit_rate_t {
  double value;

  hit_rate_t() : value(0) {}
  hit_rate_t(double numerator, double denominator) : hit_rate_t(denominator == 0 ? 0.0 : numerator / denominator) {}
  hit_rate_t(const hit_rate_t &other) : value(other.value) { clamp(); }
  hit_rate_t(hit_rate_t &&other) : value(std::move(other.value)) { clamp(); }

  explicit hit_rate_t(double _value) : value(_value) { clamp(); }

  hit_rate_t &operator=(const hit_rate_t &other) {
    value = other.value;
    clamp();
    return *this;
  }

  hit_rate_t &operator=(hit_rate_t &&other) {
    value = std::move(other.value);
    clamp();
    return *this;
  }

  hit_rate_t operator+(const hit_rate_t other) const { return hit_rate_t(value + other.value); }
  hit_rate_t operator-(const hit_rate_t other) const { return hit_rate_t(value - other.value); }

  // Multiplication and division between hit rates result in a scaler.
  double operator*(const hit_rate_t other) const { return value * other.value; }
  double operator/(const hit_rate_t other) const { return value / other.value; }

  hit_rate_t operator+(const double n) const { return hit_rate_t(value + n); }
  hit_rate_t operator-(const double n) const { return hit_rate_t(value - n); }
  hit_rate_t operator*(const double n) const { return hit_rate_t(value * n); }
  hit_rate_t operator/(const double n) const { return hit_rate_t(value / n); }

  bool operator==(const hit_rate_t &other) const { return std::abs(value - other.value) <= EPSILON; }
  bool operator!=(const hit_rate_t &other) const { return !(*this == other); }
  bool operator<(const hit_rate_t &other) const { return value < other.value; }
  bool operator>(const hit_rate_t &other) const { return !((*this < other) || (*this == other)); }
  bool operator<=(const hit_rate_t &other) const { return (*this < other) || (*this == other); }
  bool operator>=(const hit_rate_t &other) const { return !(*this < other); }

  bool operator==(const double n) const { return std::abs(value - n) <= EPSILON; }
  bool operator!=(const double n) const { return !(*this == n); }
  bool operator<(const double n) const { return value < n; }
  bool operator>(const double n) const { return !((*this < n) || (*this == n)); }
  bool operator<=(const double n) const { return (*this < n) || (*this == n); }
  bool operator>=(const double n) const { return !(*this < n); }

  hit_rate_t pow(const double exp) const { return hit_rate_t(std::pow(value, exp)); }
  hit_rate_t pow(const int exp) const { return hit_rate_t(std::pow(value, exp)); }

  void clamp() {
    value = std::max(0.0, value);
    value = std::min(1.0, value);
    if (value < EPSILON) {
      value = 0;
    }
  }

  std::string to_string() const {
    int precision = -log10(EPSILON);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(precision) << value;
    return oss.str();
  }

  hit_rate_t round() {
    const int max_precision = -log10(EPSILON);
    for (int precision = 1; precision < max_precision; precision++) {
      const double factor        = std::pow(10, precision);
      const double rounded_value = std::round(value * factor) / factor;
      if (rounded_value > value) {
        return hit_rate_t(rounded_value);
      }
    }
    return *this;
  }
};

inline hit_rate_t operator"" _hr(long double n) { return hit_rate_t(n); }
inline hit_rate_t operator"" _hr(unsigned long long n) { return hit_rate_t(static_cast<double>(n)); }

inline hit_rate_t operator+(const double n, const hit_rate_t hr) { return hit_rate_t(n + hr.value); }
inline hit_rate_t operator-(const double n, const hit_rate_t hr) { return hit_rate_t(n - hr.value); }
inline hit_rate_t operator*(const double n, const hit_rate_t hr) { return hit_rate_t(n * hr.value); }
inline hit_rate_t operator/(const double n, const hit_rate_t hr) { return hit_rate_t(n / hr.value); }

inline std::ostream &operator<<(std::ostream &os, const hit_rate_t &hr) {
  os << hr.to_string();
  return os;
}

struct rw_fractions_t {
  hit_rate_t read;
  hit_rate_t write_attempt;
  hit_rate_t write;
};

inline std::string byte_array_to_string(const u8 *array, size_t size) {
  std::stringstream ss;

  ss << "0x";
  for (size_t i = 0; i < size; i++) {
    ss << std::hex << std::setw(2) << std::setfill('0') << (int)array[i];
  }

  return ss.str();
}

namespace LibCore {

pps_t bps2pps(bps_t bps, bytes_t pkt_size);
bps_t pps2bps(pps_t pps, bytes_t pkt_size);
std::string int2hr(i64 value);
std::string scientific(double value);
std::string tput2str(u64 thpt, std::string units, bool human_readable = false);
std::string percent2str(double value, int precision);
std::string percent2str(double numerator, double denominator, int precision);
bits_t bits_from_pow2_capacity(size_t capacity);

} // namespace LibCore
