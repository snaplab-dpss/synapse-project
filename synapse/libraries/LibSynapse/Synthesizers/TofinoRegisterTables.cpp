#include <LibSynapse/Synthesizers/TofinoSynthesizer.h>
#include <LibCore/Debug.h>

#include <algorithm>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <tuple>
#include <sstream>

// The apply block with one table per register executed from several places (see the declaration
// of one_table_per_register in TofinoSynthesizer.h for why), worked out on the program as text,
// once every place is known.

namespace LibSynapse {
namespace Tofino {

namespace {

using code_t = std::string;

code_t trim(const code_t &line) {
  const size_t begin = line.find_first_not_of(" \t\r\n");
  if (begin == code_t::npos) {
    return "";
  }
  const size_t end = line.find_last_not_of(" \t\r\n");
  return line.substr(begin, end - begin + 1);
}

code_t indent_of(const code_t &line) { return line.substr(0, line.find_first_not_of(" \t")); }

bool starts_with(const code_t &text, const code_t &prefix) { return text.rfind(prefix, 0) == 0; }

// The field an expression names, without the slice: `meta.x[7:0]` is `meta.x`.
code_t base_name(const code_t &name) { return name.substr(0, name.find('[')); }

// Names in a piece of P4: fields (`meta.x`, `hdr.h.f`), locals, actions and tables. Literals such as
// `32w0x00ff` are dropped first, so that their digits are not taken for names.
std::set<code_t> names_in(code_t text) {
  static const std::regex literal("\\b[0-9]+[ws][0-9a-fA-FxX_]+\\b|\\b0x[0-9a-fA-F]+\\b|\\b[0-9]+\\b");
  static const std::regex name("[A-Za-z_][A-Za-z0-9_]*(?:\\.[A-Za-z_][A-Za-z0-9_]*)*");
  static const std::set<code_t> keywords{"bit",   "int",       "bool",     "void",       "true",    "false", "if",      "else", "apply", "hit",
                                         "miss",  "isValid",   "setValid", "setInvalid", "in_hash", "min",   "max",     "in",   "out",   "inout",
                                         "value", "out_value", "NoAction", "exact",      "ternary", "lpm",   "execute", "get",  "return"};
  text = std::regex_replace(text, literal, " ");
  std::set<code_t> names;
  for (std::sregex_iterator it(text.begin(), text.end(), name), end; it != end; ++it) {
    code_t found = it->str();
    // `hdr.h.isValid` reads the header `hdr.h`.
    for (const char *method_name : {".isValid", ".setValid", ".setInvalid", ".apply", ".execute", ".get"}) {
      const code_t method = method_name;
      if (found.size() > method.size() && found.compare(found.size() - method.size(), method.size(), method) == 0) {
        found = found.substr(0, found.size() - method.size());
      }
    }
    if (!keywords.contains(found)) {
      names.insert(found);
    }
  }
  return names;
}

// Two names touch the same storage when one is the other or a part of it (`hdr.h` and `hdr.h.f`).
bool overlap(const code_t &a, const code_t &b) {
  if (a == b) {
    return true;
  }
  const code_t &shorter = a.size() < b.size() ? a : b;
  const code_t &longer  = a.size() < b.size() ? b : a;
  return starts_with(longer, shorter) && longer[shorter.size()] == '.';
}

struct effects_t {
  std::set<code_t> reads;
  std::set<code_t> writes;
  bool barrier = false;    // Unknown statement: ordered with respect to everything.
  std::set<code_t> shared; // Tables applied from several places that this applies.

  void add(const effects_t &other) {
    reads.insert(other.reads.begin(), other.reads.end());
    writes.insert(other.writes.begin(), other.writes.end());
    barrier |= other.barrier;
    shared.insert(other.shared.begin(), other.shared.end());
  }
};

bool touches(const std::set<code_t> &a, const std::set<code_t> &b) {
  for (const code_t &x : a) {
    for (const code_t &y : b) {
      if (overlap(x, y)) {
        return true;
      }
    }
  }
  return false;
}

// Whether `later` must stay after `earlier`: one writes what the other reads or writes.
bool depends(const effects_t &earlier, const effects_t &later) {
  if (earlier.barrier || later.barrier) {
    return true;
  }
  return touches(earlier.writes, later.reads) || touches(earlier.writes, later.writes) || touches(earlier.reads, later.writes);
}

// A statement of the apply block: one line, or an if / else chain with the blocks it guards.
struct stmt_t {
  std::vector<code_t> comments;
  code_t line;                             // A simple statement.
  std::vector<code_t> heads;               // An if / else chain: `if (...) {`, `} else if (...) {`, `} else {`.
  std::vector<std::vector<stmt_t>> bodies; // One per head.
  code_t close;                            // Its closing `}`.
  effects_t effects;

  bool compound() const { return !heads.empty(); }
};

// The declarations the apply block refers to: what each action and table reads and writes.
struct declarations_t {
  std::map<code_t, effects_t> actions;
  std::map<code_t, effects_t> tables;
  std::map<code_t, std::set<code_t>> register_action_reads; // Fields a RegisterAction body reads.
};

effects_t assignment_effects(const code_t &statement) {
  static const std::regex assignment("^(?:bit<[0-9]+>\\s+)?([A-Za-z_][A-Za-z0-9_.]*(?:\\[[0-9]+:[0-9]+\\])?)\\s*=\\s*(.*);$");
  effects_t effects;
  std::smatch m;
  if (!std::regex_match(statement, m, assignment)) {
    effects.barrier = true;
    return effects;
  }
  const code_t lhs = m[1].str();
  effects.writes.insert(base_name(lhs));
  if (lhs.find('[') != code_t::npos) {
    effects.reads.insert(base_name(lhs)); // A slice keeps the rest of the field.
  }
  effects.reads.merge(names_in(m[2].str()));
  return effects;
}

declarations_t read_declarations(const std::vector<code_t> &lines) {
  static const std::regex register_action_begin("^\\s*RegisterAction[0-9]*<.*>\\([A-Za-z0-9_]+\\) ([A-Za-z0-9_]+) = \\{\\s*$");
  static const std::regex action_begin("^\\s*action ([A-Za-z0-9_]+)\\((.*)\\) \\{(.*)$");
  static const std::regex table_begin("^\\s*table ([A-Za-z0-9_]+) \\{\\s*$");
  static const std::regex execute("([A-Za-z0-9_]+)\\.execute\\(");

  declarations_t declarations;

  // RegisterActions first: actions refer to them.
  for (size_t i = 0; i < lines.size(); i++) {
    std::smatch m;
    if (!std::regex_match(lines[i], m, register_action_begin)) {
      continue;
    }
    std::set<code_t> &reads = declarations.register_action_reads[m[1].str()];
    for (i++; i < lines.size() && trim(lines[i]) != "};"; i++) {
      for (const code_t &name : names_in(lines[i])) {
        if (starts_with(name, "meta.") || starts_with(name, "hdr.")) {
          reads.insert(name);
        }
      }
    }
  }

  for (size_t i = 0; i < lines.size(); i++) {
    std::smatch m;
    if (std::regex_match(lines[i], m, action_begin)) {
      effects_t &effects = declarations.actions[m[1].str()];
      std::vector<code_t> body;
      const code_t rest = trim(m[3].str());
      if (!rest.empty()) {
        // One line: `action a(...) { x = y; }`.
        body.push_back(trim(rest.substr(0, rest.rfind('}'))));
      } else {
        const code_t indent = indent_of(lines[i]);
        for (i++; i < lines.size() && lines[i] != indent + "}"; i++) {
          body.push_back(trim(lines[i]));
        }
      }
      // A body line that does not end its statement (a hash's input list) is read whole.
      code_t pending;
      for (const code_t &line : body) {
        pending += (pending.empty() ? "" : " ") + line;
        if (pending.empty() || pending.back() != ';') {
          continue;
        }
        effects_t statement = assignment_effects(pending);
        if (statement.barrier) {
          statement         = {};
          statement.reads   = names_in(pending);
          statement.barrier = false;
        }
        for (std::sregex_iterator it(pending.begin(), pending.end(), execute), end; it != end; ++it) {
          const auto register_action = declarations.register_action_reads.find((*it)[1].str());
          if (register_action != declarations.register_action_reads.end()) {
            statement.reads.insert(register_action->second.begin(), register_action->second.end());
          }
        }
        effects.add(statement);
        pending.clear();
      }
      continue;
    }
    if (std::regex_match(lines[i], m, table_begin)) {
      declarations.tables[m[1].str()]; // Filled once every action is known (below).
    }
  }

  for (size_t i = 0; i < lines.size(); i++) {
    std::smatch m;
    if (!std::regex_match(lines[i], m, table_begin)) {
      continue;
    }
    effects_t &effects  = declarations.tables[m[1].str()];
    const code_t indent = indent_of(lines[i]);
    code_t text;
    for (i++; i < lines.size() && lines[i] != indent + "}"; i++) {
      text += lines[i] + "\n";
    }
    // The key's fields are read; so is whatever the actions read, and they write what they write.
    const size_t key = text.find("key = {");
    if (key != code_t::npos) {
      const size_t end = text.find('}', key);
      std::stringstream fields(text.substr(key + 7, end - key - 7));
      for (code_t field; std::getline(fields, field, ';');) {
        const code_t name = trim(field.substr(0, field.find(':')));
        if (!name.empty()) {
          effects.reads.insert(base_name(name));
        }
      }
    }
    const size_t actions = text.find("actions = {");
    if (actions != code_t::npos) {
      const size_t end = text.find('}', actions);
      std::stringstream names(text.substr(actions + 11, end - actions - 11));
      for (code_t action; std::getline(names, action, ';');) {
        const auto declared = declarations.actions.find(trim(action));
        if (declared != declarations.actions.end()) {
          effects.add(declared->second);
        }
      }
    }
  }

  return declarations;
}

effects_t statement_effects(const code_t &statement, const declarations_t &declarations, const std::set<code_t> &shared_tables) {
  static const std::regex table_apply("^(?:([A-Za-z_][A-Za-z0-9_.]*) = )?([A-Za-z0-9_]+)\\.apply\\(\\)(?:\\.hit|\\.miss)?;$");
  static const std::regex action_call("^([A-Za-z0-9_]+)\\((.*)\\);$");
  static const std::regex header_validity("^([A-Za-z_][A-Za-z0-9_.]*)\\.(setValid|setInvalid)\\(\\);$");
  static const std::regex in_hash("^@in_hash \\{ (.*) \\}$");

  std::smatch m;
  if (std::regex_match(statement, m, table_apply)) {
    effects_t effects;
    const auto table = declarations.tables.find(m[2].str());
    if (table == declarations.tables.end()) {
      effects.barrier = true;
      return effects;
    }
    effects = table->second;
    if (m[1].matched) {
      effects.writes.insert(m[1].str());
    }
    if (shared_tables.contains(m[2].str())) {
      effects.shared.insert(m[2].str());
    }
    return effects;
  }
  if (std::regex_match(statement, m, header_validity)) {
    effects_t effects;
    effects.writes.insert(m[1].str());
    return effects;
  }
  if (std::regex_match(statement, m, in_hash)) {
    return assignment_effects(trim(m[1].str()));
  }
  if (std::regex_match(statement, m, action_call)) {
    const auto action = declarations.actions.find(m[1].str());
    if (action == declarations.actions.end()) {
      effects_t effects;
      effects.barrier = true;
      return effects;
    }
    effects_t effects = action->second;
    effects.reads.merge(names_in(m[2].str()));
    return effects;
  }
  return assignment_effects(statement);
}

// Parses the statements of a block from `i` up to the line that closes it (left at `i`).
std::vector<stmt_t> parse_block(const std::vector<code_t> &lines, size_t &i, const declarations_t &declarations,
                                const std::set<code_t> &shared_tables) {
  std::vector<stmt_t> block;
  std::vector<code_t> comments;
  while (i < lines.size()) {
    const code_t text = trim(lines[i]);
    if (starts_with(text, "}")) {
      break;
    }
    if (text.empty() || starts_with(text, "//")) {
      comments.push_back(lines[i]);
      i++;
      continue;
    }
    stmt_t stmt;
    stmt.comments = std::move(comments);
    comments.clear();
    if (text.back() == '{') {
      // An if / else chain (or any other block, kept in place).
      const bool chain = starts_with(text, "if");
      stmt.heads.push_back(lines[i]);
      stmt.effects.reads = names_in(text);
      i++;
      while (true) {
        stmt.bodies.push_back(parse_block(lines, i, declarations, shared_tables));
        assert_or_panic(i < lines.size(), "Unbalanced block in the apply block");
        const code_t closing = trim(lines[i]);
        if (starts_with(closing, "} else") && closing.back() == '{') {
          stmt.heads.push_back(lines[i]);
          stmt.effects.reads.merge(names_in(closing));
          i++;
          continue;
        }
        stmt.close = lines[i];
        i++;
        break;
      }
      for (const std::vector<stmt_t> &body : stmt.bodies) {
        for (const stmt_t &inner : body) {
          stmt.effects.add(inner.effects);
        }
      }
      stmt.effects.barrier |= !chain;
    } else {
      stmt.line    = lines[i];
      stmt.effects = statement_effects(text, declarations, shared_tables);
      i++;
    }
    block.push_back(std::move(stmt));
  }
  if (!comments.empty()) {
    // Trailing comments stay where they were.
    stmt_t stmt;
    stmt.comments = std::move(comments);
    block.push_back(std::move(stmt));
  }
  return block;
}

bool is_comment_only(const stmt_t &stmt) { return stmt.line.empty() && !stmt.compound(); }

// Drops an assignment that repeats an earlier one of the block when nothing in between changed what
// it reads or the field it sets: the places of one register each copy the same index into its
// field, and every copy would hold the register tables behind it in their original order.
void drop_repeated_assignments(std::vector<stmt_t> &block) {
  for (stmt_t &stmt : block) {
    for (std::vector<stmt_t> &body : stmt.bodies) {
      drop_repeated_assignments(body);
    }
  }
  std::vector<bool> repeated(block.size(), false);
  for (size_t i = 0; i < block.size(); i++) {
    if (block[i].compound() || block[i].line.empty() || block[i].effects.barrier || block[i].effects.writes.size() != 1 ||
        !block[i].effects.shared.empty()) {
      continue;
    }
    const code_t text = trim(block[i].line);
    for (size_t j = i + 1; j < block.size(); j++) {
      if (!block[j].compound() && trim(block[j].line) == text) {
        repeated[j] = true;
        continue;
      }
      if (block[j].effects.barrier || touches(block[j].effects.writes, block[i].effects.reads) ||
          touches(block[j].effects.writes, block[i].effects.writes)) {
        break;
      }
    }
  }
  std::vector<stmt_t> kept;
  for (size_t i = 0; i < block.size(); i++) {
    if (repeated[i]) {
      // Its comments go with the statement after it.
      if (i + 1 < block.size()) {
        block[i + 1].comments.insert(block[i + 1].comments.begin(), block[i].comments.begin(), block[i].comments.end());
      }
      continue;
    }
    kept.push_back(std::move(block[i]));
  }
  block = std::move(kept);
}

// For each block, the statements that must come after each statement (transitively).
std::vector<std::set<size_t>> block_order(const std::vector<stmt_t> &block) {
  std::vector<std::set<size_t>> after(block.size());
  for (size_t j = 0; j < block.size(); j++) {
    for (size_t i = 0; i < j; i++) {
      if (!is_comment_only(block[i]) && !is_comment_only(block[j]) && depends(block[i].effects, block[j].effects)) {
        after[i].insert(j);
      }
    }
  }
  // Transitive closure, from the last statement up.
  for (size_t k = block.size(); k-- > 0;) {
    std::set<size_t> closure = after[k];
    for (size_t j : after[k]) {
      closure.insert(after[j].begin(), after[j].end());
    }
    after[k] = closure;
  }
  return after;
}

// The order every path must apply the shared tables in: A before B wherever some block needs a
// statement applying A ahead of one applying B. Fails on a cycle.
void collect_constraints(const std::vector<stmt_t> &block, std::map<code_t, std::set<code_t>> &before) {
  const std::vector<std::set<size_t>> after = block_order(block);
  for (size_t i = 0; i < block.size(); i++) {
    for (size_t j : after[i]) {
      for (const code_t &a : block[i].effects.shared) {
        for (const code_t &b : block[j].effects.shared) {
          if (a != b) {
            before[a].insert(b);
          }
        }
      }
    }
    for (const std::vector<stmt_t> &body : block[i].bodies) {
      collect_constraints(body, before);
    }
  }
}

std::optional<std::map<code_t, size_t>> rank_shared_tables(const std::vector<stmt_t> &block, const std::vector<code_t> &first_seen, code_t &why) {
  std::map<code_t, std::set<code_t>> before;
  collect_constraints(block, before);

  std::map<code_t, size_t> incoming;
  for (const code_t &table : first_seen) {
    incoming[table];
  }
  for (const auto &[a, bs] : before) {
    for (const code_t &b : bs) {
      incoming[b]++;
    }
  }
  // Kahn's algorithm, picking among the ready tables the one seen first in the program.
  std::map<code_t, size_t> rank;
  while (rank.size() < first_seen.size()) {
    const auto ready = std::find_if(first_seen.begin(), first_seen.end(), [&](const code_t &t) { return !rank.contains(t) && incoming[t] == 0; });
    if (ready == first_seen.end()) {
      for (const code_t &t : first_seen) {
        if (!rank.contains(t)) {
          why += (why.empty() ? "" : ", ") + t;
        }
      }
      return std::nullopt;
    }
    rank[*ready] = rank.size();
    for (const code_t &b : before[*ready]) {
      incoming[b]--;
    }
  }
  return rank;
}

// Reorders a block within its dependencies: the statements that apply no shared table first, in
// their own order, then those that do, by the rank of their tables.
bool schedule(std::vector<stmt_t> &block, const std::map<code_t, size_t> &rank) {
  for (stmt_t &stmt : block) {
    for (std::vector<stmt_t> &body : stmt.bodies) {
      if (!schedule(body, rank)) {
        return false;
      }
    }
  }

  const std::vector<std::set<size_t>> after = block_order(block);
  const auto min_rank                       = [&](const stmt_t &stmt) {
    size_t lowest = std::numeric_limits<size_t>::max();
    for (const code_t &table : stmt.effects.shared) {
      lowest = std::min(lowest, rank.at(table));
    }
    return lowest;
  };
  const auto max_rank = [&](const stmt_t &stmt) {
    size_t highest = 0;
    for (const code_t &table : stmt.effects.shared) {
      highest = std::max(highest, rank.at(table));
    }
    return highest;
  };

  // Comment-only entries keep their place relative to the statement that follows them.
  std::vector<size_t> waiting(block.size(), 0);
  std::vector<std::set<size_t>> successors(block.size());
  for (size_t i = 0; i < block.size(); i++) {
    for (size_t j : after[i]) {
      successors[i].insert(j);
    }
  }
  // Shared tables in rank order: a statement whose tables all rank below another's goes first.
  // Two whose ranks interleave keep the order they had.
  for (size_t i = 0; i < block.size(); i++) {
    for (size_t j = 0; j < block.size(); j++) {
      if (i == j || block[i].effects.shared.empty() || block[j].effects.shared.empty()) {
        continue;
      }
      const bool below      = max_rank(block[i]) < min_rank(block[j]);
      const bool interleave = !below && !(max_rank(block[j]) < min_rank(block[i]));
      if (below || (interleave && i < j)) {
        if (after[j].contains(i)) {
          return false; // Its dependencies want the opposite order.
        }
        successors[i].insert(j);
      }
    }
  }
  for (size_t i = 0; i < block.size(); i++) {
    for (size_t j : successors[i]) {
      waiting[j]++;
    }
  }

  std::vector<stmt_t> scheduled;
  std::vector<bool> done(block.size(), false);
  while (scheduled.size() < block.size()) {
    std::optional<size_t> pick;
    for (size_t i = 0; i < block.size() && !pick; i++) {
      if (!done[i] && waiting[i] == 0 && block[i].effects.shared.empty()) {
        pick = i;
      }
    }
    for (size_t i = 0; i < block.size() && !pick; i++) {
      if (!done[i] && waiting[i] == 0) {
        pick = i;
      }
    }
    if (!pick) {
      return false;
    }
    done[*pick] = true;
    for (size_t j : successors[*pick]) {
      waiting[j]--;
    }
    scheduled.push_back(std::move(block[*pick]));
  }
  block = std::move(scheduled);
  return true;
}

void write_block(const std::vector<stmt_t> &block, std::vector<code_t> &out) {
  for (const stmt_t &stmt : block) {
    out.insert(out.end(), stmt.comments.begin(), stmt.comments.end());
    if (stmt.compound()) {
      for (size_t k = 0; k < stmt.heads.size(); k++) {
        out.push_back(stmt.heads[k]);
        write_block(stmt.bodies[k], out);
      }
      out.push_back(stmt.close);
    } else if (!stmt.line.empty()) {
      out.push_back(stmt.line);
    }
  }
}

// Splits `a, b(c, d), e` at its top-level commas.
std::vector<code_t> split_arguments(const code_t &text) {
  std::vector<code_t> arguments;
  int depth = 0;
  code_t current;
  for (char c : text) {
    if (c == '(' || c == '[' || c == '{') {
      depth++;
    } else if (c == ')' || c == ']' || c == '}') {
      depth--;
    }
    if (c == ',' && depth == 0) {
      arguments.push_back(trim(current));
      current.clear();
      continue;
    }
    current += c;
  }
  if (!trim(current).empty()) {
    arguments.push_back(trim(current));
  }
  return arguments;
}

bits_t index_field_bits(u32 capacity) {
  bits_t bits = 0;
  while ((1ull << bits) < capacity) {
    bits++;
  }
  return bits <= 8 ? 8 : bits <= 16 ? 16 : 32;
}

} // namespace

code_t TofinoSynthesizer::one_table_per_register(const code_t &program) const {
  std::vector<code_t> lines;
  {
    std::stringstream in(program);
    for (code_t line; std::getline(in, line);) {
      lines.push_back(line);
    }
  }

  // The ingress control's apply block.
  const auto control = std::find_if(lines.begin(), lines.end(), [](const code_t &l) { return starts_with(l, "control Ingress("); });
  if (control == lines.end()) {
    return program;
  }
  const auto apply_it = std::find(control, lines.end(), "  apply {");
  if (apply_it == lines.end()) {
    return program;
  }
  const size_t apply_begin = apply_it - lines.begin();
  size_t apply_end         = apply_begin + 1;
  for (int depth = 1; apply_end < lines.size(); apply_end++) {
    const code_t text = trim(lines[apply_end]);
    if (!text.empty() && text.front() == '}') {
      depth--;
    }
    if (!text.empty() && text.back() == '{') {
      depth++;
    }
    if (depth == 0) {
      break;
    }
  }

  // The places each register is executed from.
  static const std::regex exec_call("^(\\s*)(regexec_[A-Za-z0-9_]+)\\(\\);\\s*$");
  std::map<DS_ID, std::vector<code_t>> sites_of; // Register -> its executing actions, in program order.
  std::vector<DS_ID> registers_seen;
  for (size_t i = apply_begin; i < apply_end; i++) {
    std::smatch m;
    if (!std::regex_match(lines[i], m, exec_call)) {
      continue;
    }
    const auto site = register_sites.find(m[2].str());
    if (site == register_sites.end()) {
      continue;
    }
    std::vector<code_t> &sites = sites_of[site->second.reg];
    if (sites.empty()) {
      registers_seen.push_back(site->second.reg);
    }
    sites.push_back(m[2].str());
  }
  std::vector<DS_ID> merged;
  for (const DS_ID &reg : registers_seen) {
    if (sites_of.at(reg).size() > 1) {
      merged.push_back(reg);
    }
  }
  if (merged.empty()) {
    return program;
  }

  // Each executing action: its line and the execute's arguments.
  static const std::regex action_begin("^\\s*action (regexec_[A-Za-z0-9_]+)\\(\\) \\{\\s*$");
  std::map<code_t, size_t> execute_line; // Executing action -> the line with its execute.
  for (size_t i = 0; i < lines.size(); i++) {
    std::smatch m;
    if (std::regex_match(lines[i], m, action_begin) && register_sites.contains(m[1].str())) {
      execute_line[m[1].str()] = i + 1;
    }
  }
  const auto execute_arguments = [&](const code_t &action) {
    const code_t &line = lines.at(execute_line.at(action));
    const size_t open  = line.find(".execute(");
    const size_t close = line.rfind(')');
    return split_arguments(line.substr(open + 9, close - open - 9));
  };

  // Metadata fields and their widths.
  static const std::regex field_decl("^\\s*bit<([0-9]+)> ([A-Za-z0-9_]+);.*$");
  const auto metadata = std::find(lines.begin(), lines.end(), "struct synapse_ingress_metadata_t {");
  std::map<code_t, bits_t> field_bits;
  for (auto it = metadata; it != lines.end() && trim(*it) != "}"; ++it) {
    std::smatch m;
    if (std::regex_match(*it, m, field_decl)) {
      field_bits["meta." + m[2].str()] = static_cast<bits_t>(std::stoul(m[1].str()));
    }
  }

  std::vector<code_t> new_fields;                       // Declarations for the metadata struct.
  std::vector<code_t> new_tables;                       // Declarations ahead of the apply block.
  std::vector<code_t> new_hashes;                       // Hash declarations, by the hash they copy.
  std::map<code_t, code_t> rename;                      // Output fields -> the register's one field per width.
  std::map<code_t, std::vector<code_t>> site_prelude;   // Executing action -> statements ahead of its table.
  std::map<code_t, std::vector<code_t>> hash_additions; // Hash calculation action -> statements it adds.

  // The index: one field per index the NF reads registers at, shared by every register read there.
  std::vector<std::pair<klee::ref<klee::Expr>, code_t>> index_fields;
  std::vector<std::pair<std::vector<std::pair<code_t, klee::ref<klee::Expr>>>, code_t>> per_placement_fields;
  const auto index_field_for = [&](klee::ref<klee::Expr> index, u32 capacity) -> code_t {
    for (const auto &[expr, field] : index_fields) {
      if (expr->compare(*index) == 0) {
        return field;
      }
    }
    const code_t field = "meta.register_index_" + std::to_string(index_fields.size());
    const bits_t bits  = index_field_bits(capacity);
    new_fields.push_back("  bit<" + std::to_string(bits) + "> " + field.substr(5) + ";");
    field_bits[field] = bits;
    index_fields.emplace_back(index, field);
    return field;
  };

  // A hash's low bits as an index: the hash unit writes them into the index field, through a
  // second, narrower hash over the same inputs in the same action. Copied there afterwards they
  // would cost a stage between the hash and the register.
  static const std::regex hash_low_bits("^\\(bit<[0-9]+>\\)([A-Za-z0-9_]+)\\[([0-9]+):0\\]$");
  std::set<code_t> narrowed_hashes;
  std::set<std::tuple<code_t, code_t, code_t>> index_writes; // (action, field, narrow hash) already added.
  const auto hash_writes_index = [&](const code_t &hash_value, bits_t kept, const code_t &field) -> bool {
    static const std::regex get_begin("^\\s*([A-Za-z0-9_]+) = ([A-Za-z0-9_]+)\\.get\\(\\{\\s*$");
    for (size_t i = 0; i < lines.size(); i++) {
      std::smatch m;
      if (!std::regex_match(lines[i], m, get_begin) || m[1].str() != hash_value) {
        continue;
      }
      const code_t hash = m[2].str();
      std::vector<code_t> inputs;
      size_t j = i + 1;
      for (; j < lines.size() && trim(lines[j]) != "});"; j++) {
        inputs.push_back(lines[j]);
      }
      // The action the get is in.
      code_t action;
      for (size_t k = i; k-- > 0;) {
        std::smatch a;
        static const std::regex any_action("^\\s*action ([A-Za-z0-9_]+)\\(.*$");
        if (std::regex_match(lines[k], a, any_action)) {
          action = a[1].str();
          break;
        }
      }
      // The hash's declaration, with its @symmetric pairs.
      static const std::regex hash_decl("^\\s*Hash<bit<[0-9]+>>\\((.*)\\) ([A-Za-z0-9_]+);\\s*$");
      for (size_t k = 0; k < lines.size(); k++) {
        std::smatch d;
        if (!std::regex_match(lines[k], d, hash_decl) || d[2].str() != hash) {
          continue;
        }
        const code_t narrow = hash + "_low" + std::to_string(kept);
        if (narrowed_hashes.insert(narrow).second) {
          code_t declaration;
          for (size_t p = k; p-- > 0 && starts_with(trim(lines[p]), "@symmetric");) {
            declaration = lines[p] + "\n" + declaration;
          }
          declaration += indent_of(lines[k]) + "Hash<bit<" + std::to_string(kept) + ">>(" + d[1].str() + ") " + narrow + ";";
          new_hashes.push_back(declaration);
        }
        // Registers sharing the index share the write.
        if (!index_writes.emplace(action, field, narrow).second) {
          return true;
        }
        std::vector<code_t> &added = hash_additions[action];
        const code_t indent        = indent_of(lines[i]);
        const code_t cast          = field_bits.at(field) == kept ? "" : "(" + Transpiler::type_from_size(field_bits.at(field)) + ")";
        added.push_back(indent + field + " = " + cast + narrow + ".get({");
        added.insert(added.end(), inputs.begin(), inputs.end());
        added.push_back(lines[j]);
        return true;
      }
    }
    return false;
  };

  std::map<code_t, std::pair<DS_ID, size_t>> selector_of; // Executing action -> (register, its entry).
  for (const DS_ID &reg : merged) {
    const std::vector<code_t> &actions = sites_of.at(reg);
    const code_t selector              = "meta." + reg + "_op";
    new_fields.push_back("  bit<8> " + reg + "_op;");

    // Outputs: one field per width for the register, whatever place returns it.
    std::map<bits_t, code_t> output_of_width;
    for (const code_t &action : actions) {
      const code_t &line = lines.at(execute_line.at(action));
      std::vector<code_t> outputs;
      const size_t equals = line.find(" = ");
      if (equals != code_t::npos && line.find(".execute(") > equals) {
        outputs.push_back(trim(line.substr(0, equals)));
      }
      const std::vector<code_t> arguments = execute_arguments(action);
      outputs.insert(outputs.end(), arguments.begin() + 1, arguments.end());
      for (const code_t &output : outputs) {
        const auto bits = field_bits.find(output);
        if (bits == field_bits.end()) {
          continue;
        }
        const auto [it, inserted] = output_of_width.emplace(bits->second, output);
        if (!inserted && it->second != output) {
          rename[output] = it->second;
        }
      }
    }

    // The index field, and how every place fills it.
    const register_site_t &first = register_sites.at(actions.front());
    const bool same_index =
        std::all_of(actions.begin(), actions.end(), [&](const code_t &a) { return register_sites.at(a).index->compare(*first.index) == 0; });
    // Indexed differently at different places, the register gets a field of its own -- shared with
    // the registers indexed like it at the same places, the words of one vector split in several
    // registers (they would otherwise copy the same value into a field each).
    std::vector<std::pair<code_t, klee::ref<klee::Expr>>> placement;
    for (const code_t &action : actions) {
      placement.emplace_back(action.substr(action.find(reg) + reg.size()), register_sites.at(action).index);
    }
    code_t field;
    if (same_index) {
      field = index_field_for(first.index, first.capacity);
    } else {
      for (const auto &[other_placement, other_field] : per_placement_fields) {
        if (other_placement.size() == placement.size() &&
            std::equal(placement.begin(), placement.end(), other_placement.begin(),
                       [](const auto &a, const auto &b) { return a.first == b.first && a.second->compare(*b.second) == 0; })) {
          field = other_field;
          break;
        }
      }
      if (field.empty()) {
        field             = "meta." + reg + "_index";
        const bits_t bits = index_field_bits(first.capacity);
        new_fields.push_back("  bit<" + std::to_string(bits) + "> " + reg + "_index;");
        field_bits[field] = bits;
        per_placement_fields.emplace_back(placement, field);
      }
    }
    for (size_t k = 0; k < actions.size(); k++) {
      const code_t &action                = actions[k];
      const std::vector<code_t> arguments = execute_arguments(action);
      const code_t operand                = arguments.front();
      std::smatch m;
      bool written_by_hash = false;
      if (std::regex_match(operand, m, hash_low_bits)) {
        const bits_t kept = static_cast<bits_t>(std::stoul(m[2].str()) + 1);
        written_by_hash   = hash_writes_index(m[1].str(), kept, field);
      }
      if (!written_by_hash) {
        site_prelude[action].push_back(field + " = (" + Transpiler::type_from_size(field_bits.at(field)) + ")(" + operand + ");");
      }
      code_t &line        = lines.at(execute_line.at(action));
      const size_t open   = line.find(".execute(");
      const size_t close  = line.rfind(')');
      code_t rest         = arguments.size() > 1 ? line.substr(open + 9 + operand.size(), close - open - 9 - operand.size()) : "";
      line                = line.substr(0, open + 9) + "(bit<32>)" + field + rest + line.substr(close);
      selector_of[action] = {reg, k + 1};
      site_prelude[action].push_back(selector + " = " + std::to_string(k + 1) + ";");
    }

    new_tables.push_back("  table " + reg + "_tbl {");
    new_tables.push_back("    key = { " + selector + ": exact; }");
    code_t list;
    for (const code_t &action : actions) {
      list += action + "; ";
    }
    new_tables.push_back("    actions = { " + list + "NoAction; }");
    new_tables.push_back("    const entries = {");
    for (size_t k = 0; k < actions.size(); k++) {
      new_tables.push_back("      " + std::to_string(k + 1) + " : " + actions[k] + "();");
    }
    new_tables.push_back("    }");
    new_tables.push_back("    default_action = NoAction();");
    new_tables.push_back("    size = " + std::to_string(actions.size()) + ";");
    new_tables.push_back("  }");
  }

  // Rewrite: hash additions, the calls, the outputs' names, and the new declarations.
  std::vector<code_t> rewritten;
  {
    static const std::regex any_action("^\\s*action ([A-Za-z0-9_]+)\\(.*$");
    std::optional<code_t> in_action;
    for (size_t i = 0; i < lines.size(); i++) {
      std::smatch m;
      if (i == apply_begin) {
        rewritten.insert(rewritten.end(), new_tables.begin(), new_tables.end());
      }
      if (std::regex_match(lines[i], m, any_action)) {
        in_action = m[1].str();
      }
      if (i >= apply_begin && i < apply_end && std::regex_match(lines[i], m, exec_call) && selector_of.contains(m[2].str())) {
        const code_t indent = m[1].str();
        for (const code_t &statement : site_prelude.at(m[2].str())) {
          rewritten.push_back(indent + statement);
        }
        rewritten.push_back(indent + selector_of.at(m[2].str()).first + "_tbl.apply();");
        continue;
      }
      rewritten.push_back(lines[i]);
      if (lines[i] == "struct synapse_ingress_metadata_t {") {
        rewritten.insert(rewritten.end(), new_fields.begin(), new_fields.end());
      }
      static const std::regex hash_decl("^\\s*Hash<bit<[0-9]+>>\\(.*\\) ([A-Za-z0-9_]+);\\s*$");
      if (std::regex_match(lines[i], m, hash_decl)) {
        for (const code_t &declaration : new_hashes) {
          if (declaration.find(") " + m[1].str() + "_low") != code_t::npos) {
            rewritten.push_back(declaration);
          }
        }
      }
      // A hash calculation: the narrow copies after its get.
      if (in_action && hash_additions.contains(*in_action) && trim(lines[i]) == "});") {
        const std::vector<code_t> &added = hash_additions.at(*in_action);
        rewritten.insert(rewritten.end(), added.begin(), added.end());
        hash_additions.erase(*in_action);
      }
    }
  }
  if (!rename.empty()) {
    for (code_t &line : rewritten) {
      for (const auto &[from, to] : rename) {
        const std::regex word(std::regex_replace(from, std::regex("\\."), "\\.") + "\\b");
        line = std::regex_replace(line, word, to);
      }
    }
  }

  // The apply block again, now with the shared tables: parsed, ordered, written back.
  const auto new_control = std::find_if(rewritten.begin(), rewritten.end(), [](const code_t &l) { return starts_with(l, "control Ingress("); });
  const size_t begin     = std::find(new_control, rewritten.end(), "  apply {") - rewritten.begin();

  // The tables the block applies from several places.
  std::map<code_t, size_t> applications;
  std::vector<code_t> first_seen;
  static const std::regex application("([A-Za-z0-9_]+)\\.apply\\(\\)");
  size_t end = begin + 1;
  for (int depth = 1; end < rewritten.size(); end++) {
    const code_t text = trim(rewritten[end]);
    if (!text.empty() && text.front() == '}') {
      depth--;
    }
    if (!text.empty() && text.back() == '{') {
      depth++;
    }
    if (depth == 0) {
      break;
    }
    for (std::sregex_iterator it(text.begin(), text.end(), application), stop; it != stop; ++it) {
      if (applications[(*it)[1].str()]++ == 0) {
        first_seen.push_back((*it)[1].str());
      }
    }
  }
  std::set<code_t> shared_tables;
  std::vector<code_t> shared_in_order;
  for (const code_t &table : first_seen) {
    if (applications.at(table) > 1) {
      shared_tables.insert(table);
      shared_in_order.push_back(table);
    }
  }

  const declarations_t declarations = read_declarations(rewritten);
  size_t i                          = begin + 1;
  std::vector<stmt_t> block         = parse_block(rewritten, i, declarations, shared_tables);
  assert_or_panic(i == end, "The apply block did not parse to its end");
  drop_repeated_assignments(block);

  code_t why;
  const std::optional<std::map<code_t, size_t>> rank = rank_shared_tables(block, shared_in_order, why);
  if (!rank || !schedule(block, *rank)) {
    // The paths need these tables in different orders: no program applies each of them once.
    std::cerr << "warning: one table per register abandoned, the paths order these tables differently: " << (why.empty() ? "(a block)" : why) << "\n";
    return program;
  }

  std::vector<code_t> out(rewritten.begin(), rewritten.begin() + begin + 1);
  write_block(block, out);
  out.insert(out.end(), rewritten.begin() + end, rewritten.end());

  std::stringstream result;
  for (const code_t &line : out) {
    result << line << "\n";
  }
  return result.str();
}

} // namespace Tofino
} // namespace LibSynapse
