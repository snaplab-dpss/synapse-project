#include <LibSynapse/Modules/Tofino/DataStructures/CountMinSketch.h>

#include <cassert>
#include <iostream>

namespace LibSynapse {
namespace Tofino {

using LibCore::bits_from_pow2_capacity;

namespace {

std::vector<Hash> build_hashes(DS_ID id, u32 height, const std::vector<bits_t> &keys, bits_t hash_size) {
  assert(height <= CRC32_BANK_SIZE && "Not enough CRC polynomials for the number of rows");

  std::vector<Hash> hashes;
  for (size_t i = 0; i < height; i++) {
    Hash hash(id + "_hash_" + std::to_string(i), keys, hash_size, CRC32_BANK[i]);
    hashes.push_back(hash);
  }

  return hashes;
}

std::vector<Register> build_rows(const tna_properties_t &properties, DS_ID id, u32 width, u32 height) {
  std::vector<Register> rows;
  const bits_t hash_size    = bits_from_pow2_capacity(width);
  const bits_t counter_size = 32;

  for (size_t i = 0; i < height; i++) {
    Register row(properties, id + "_row_" + std::to_string(i), width, hash_size, counter_size,
                 {RegisterActionType::Read, RegisterActionType::Increment, RegisterActionType::IncrementAndReturnNewValue});
    rows.push_back(row);
  }

  return rows;
}

} // namespace

CountMinSketch::CountMinSketch(const tna_properties_t &properties, DS_ID _id, const std::vector<bits_t> &_keys, u32 _width, u32 _height)
    : DS(DSType::CountMinSketch, false, _id), width(_width), height(_height), hash_size(bits_from_pow2_capacity(_width)),
      hashes(build_hashes(_id, _height, _keys, hash_size)), rows(build_rows(properties, _id, _width, _height)) {
  assert(width > 0 && "Width must be greater than 0");
  assert(height > 0 && "Height must be greater than 0");
  assert(hashes.size() == height && "Invalid number of hashes");
  assert(rows.size() == height && "Invalid number of rows");
}

CountMinSketch::CountMinSketch(const CountMinSketch &other)
    : DS(other.type, other.primitive, other.id), width(other.width), height(other.height), hash_size(other.hash_size), hashes(other.hashes),
      rows(other.rows) {}

DS *CountMinSketch::clone() const { return new CountMinSketch(*this); }

void CountMinSketch::debug() const {
  std::cerr << "\n";
  std::cerr << "======== COUNT MIN SKETCH ========\n";
  std::cerr << "ID:     " << id << "\n";
  std::cerr << "Width:  " << width << "\n";
  std::cerr << "Height: " << height << "\n";
  std::cerr << "==============================\n";
}

std::vector<std::unordered_set<const DS *>> CountMinSketch::get_internal() const {
  std::vector<std::unordered_set<const DS *>> internal_ds;

  assert(rows.size() == height && "Invalid number of rows");
  assert(hashes.size() == height && "Invalid number of hashes");

  internal_ds.emplace_back();
  for (const Hash &hash : hashes) {
    internal_ds.back().insert(&hash);
  }

  internal_ds.emplace_back();
  for (const Register &row : rows) {
    internal_ds.back().insert(&row);
  }

  return internal_ds;
}

} // namespace Tofino
} // namespace LibSynapse