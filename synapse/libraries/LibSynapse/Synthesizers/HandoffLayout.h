#pragma once

#include <LibSynapse/ExecutionPlan.h>

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace LibSynapse {

// What the data plane hands the controller besides the cpu header: its state header, whole,
// right after it. The words every packet to the controller carries, in header order, and the
// value each holds at a hand-off, by the symbol the controller knows it as. The Tofino synthesizer
// fills it while it emits; the controller synthesizer reads those words as those symbols.
struct handoff_layout_t {
  // Whether the cpu header carries, first among its extra fields, the ingress clock at the
  // hand-off (ingress_mac_tstamp[47:16]): the controller's `now` for the packet, since the host's
  // is another clock and the values the data plane computed from its own time (a value in ticks)
  // would not match those the controller recomputes.
  bool ships_time = false;
  // Whether it also carries the 16 bits below those (ingress_mac_tstamp[15:0]), next: an NF that
  // reads its clock finer than 65 us needs them on the controller as well.
  bool ships_time_low = false;
  // Padding bits before each field after the cpu header's fixed part (time, time_low, then the
  // shipped values, in order), so that every field starts at a multiple of its width, as bf-p4c
  // splits a misaligned field and a stateful ALU's output cannot always be split that way.
  std::vector<bits_t> cpu_field_padding;
  std::vector<std::pair<std::string, unsigned>> state_words;                                  // (word, width in bits)
  std::unordered_map<ep_node_id_t, std::unordered_map<std::string, std::string>> symbol_word; // hand-off -> symbol -> word
  // Symbols the data plane ships as a P4 bool: the word holds one meaningful bit, its least
  // significant, and @padding above it. bf-p4c overlays that padding with fields of headers it
  // believes cannot be live at the same time, so on a recirculated packet the word reaches the
  // controller with those bits set. The controller reads the whole word, so it has to drop them.
  std::unordered_set<std::string> bool_symbols;
  // The cpu header field each hand-off ships each symbol in, as the data plane declares a field per
  // variable holding a value: two symbols may share one (one table's result, read on several
  // paths), and one symbol name may be in different fields at different hand-offs.
  std::unordered_map<ep_node_id_t, std::unordered_map<std::string, std::string>> cpu_symbol_field; // hand-off -> symbol -> field
};

} // namespace LibSynapse
