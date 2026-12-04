#pragma once

namespace LibSynapse {

// Marks the code that runs while the search looks ahead: a speculation estimates what the rest of
// a plan will cost from where the plan stands now, and some checks only make sense for a decision
// that is actually being made.
class SpeculationScope {
private:
  static inline thread_local int depth = 0;

public:
  SpeculationScope() { depth++; }
  ~SpeculationScope() { depth--; }

  SpeculationScope(const SpeculationScope &)            = delete;
  SpeculationScope &operator=(const SpeculationScope &) = delete;

  static bool active() { return depth > 0; }
};

} // namespace LibSynapse
