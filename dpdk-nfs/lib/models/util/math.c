#include "lib/util/math.h"

#include <klee/klee.h>
#include <stdint.h>

unsigned hash_obj(void *obj, unsigned size_bytes) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)obj, "obj");
  klee_trace_param_tagged_ptr(obj, size_bytes, "obj", "obj", TD_IN);
  klee_trace_param_u32(size_bytes, "size");
  return klee_int("hash");
}

unsigned hash_obj_symmetric(void *obj, unsigned size_bytes, const struct symmetric_pair *pairs, unsigned pair_count) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)obj, "obj");
  klee_trace_param_tagged_ptr(obj, size_bytes, "obj", "obj", TD_IN);
  klee_trace_param_u32(size_bytes, "size");
  klee_trace_param_u64((uint64_t)pairs, "pairs");
  klee_trace_param_tagged_ptr((void *)pairs, pair_count * sizeof(struct symmetric_pair), "pairs", "pairs", TD_IN);
  klee_trace_param_u32(pair_count, "pair_count");
  return klee_int("hash");
}

unsigned count_trailing_zeros(unsigned x) {
  klee_trace_ret();
  klee_trace_param_u32(x, "x");
  return klee_int("trailing_zeros");
}

unsigned find_first_set_bit(unsigned x) {
  klee_trace_ret();
  klee_trace_param_u32(x, "x");
  return klee_int("first_set_bit");
}

unsigned min(unsigned a, unsigned b) {
  klee_trace_ret();
  klee_trace_param_u32(a, "a");
  klee_trace_param_u32(b, "b");
  return klee_int("min");
}

unsigned max(unsigned a, unsigned b) {
  klee_trace_ret();
  klee_trace_param_u32(a, "a");
  klee_trace_param_u32(b, "b");
  return klee_int("max");
}

unsigned rotate_left(unsigned x, unsigned n) {
  klee_trace_ret();
  klee_trace_param_u32(x, "x");
  klee_trace_param_u32(n, "n");
  return klee_int("rotated");
}

unsigned power_of_two(unsigned exponent) {
  klee_trace_ret();
  klee_trace_param_u32(exponent, "exponent");
  return klee_int("power_of_two");
}

unsigned divide(unsigned numerator, unsigned denominator) {
  klee_trace_ret();
  klee_trace_param_u32(numerator, "numerator");
  klee_trace_param_u32(denominator, "denominator");
  return klee_int("quotient");
}

unsigned approximate_square(unsigned x, unsigned significant_bits) {
  klee_trace_ret();
  klee_trace_param_u32(x, "x");
  klee_trace_param_u32(significant_bits, "significant_bits");
  return klee_int("approximate_square");
}

unsigned ln(unsigned x, unsigned scale) {
  klee_trace_ret();
  klee_trace_param_u32(x, "x");
  klee_trace_param_u32(scale, "scale");
  return klee_int("ln");
}

void crc32_hasher_init(struct crc32_hasher *hasher, const struct crc32_config *config) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)hasher, "hasher");
  klee_trace_param_u32(config->coeff, "polynomial");
  klee_trace_param_u32(config->reversed, "reversed");
  klee_trace_param_u32(config->init, "init");
  klee_trace_param_u32(config->xor_out, "xor_out");

  hasher->config = *config;
}

uint32_t crc32_hasher_hash(const struct crc32_hasher *hasher, const void *data, size_t size) {
  klee_trace_ret();
  klee_trace_param_u64((uint64_t)hasher, "hasher");
  klee_trace_param_tagged_ptr((void *)data, size, "data", "data", TD_IN);
  klee_trace_param_u32(size, "size");

  return klee_int("hash");
}
