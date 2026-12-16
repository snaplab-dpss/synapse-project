#pragma once

#include <string>
#include <unordered_set>

namespace LibBDD {

enum class StateEffect { None, Stores };

struct function_t {
  std::unordered_set<std::string> generated_symbols;
  StateEffect state_effect;
};

const function_t &get_function(const std::string &name);

} // namespace LibBDD
