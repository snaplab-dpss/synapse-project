#include <LibSynapse/Synthesizers/TofinoSynthesizer.h>
#include <LibCore/Debug.h>
#include <LibCore/Strings.h>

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

using LibCore::trim;

namespace {

using code_t = std::string;

code_t indent_of(const code_t &line) { return line.substr(0, line.find_first_not_of(" \t")); }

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
  return longer.starts_with(shorter) && longer[shorter.size()] == '.';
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

void add_reads_of_executed_register_actions(const code_t &statement, const declarations_t &declarations, effects_t &effects) {
  static const std::regex execute("([A-Za-z0-9_]+)\\.execute\\(");
  for (std::sregex_iterator it(statement.begin(), statement.end(), execute), end; it != end; ++it) {
    const auto register_action = declarations.register_action_reads.find((*it)[1].str());
    if (register_action != declarations.register_action_reads.end()) {
      effects.reads.insert(register_action->second.begin(), register_action->second.end());
    }
  }
}

size_t block_end(const std::vector<code_t> &lines, size_t begin) {
  int depth = 0;
  for (size_t i = begin; i < lines.size(); i++) {
    for (char c : lines[i]) {
      depth += c == '{' ? 1 : c == '}' ? -1 : 0;
    }
    if (depth == 0) {
      return i;
    }
  }
  panic("Unbalanced block at: %s", lines[begin].c_str());
}

declarations_t read_declarations(const std::vector<code_t> &lines) {
  static const std::regex register_action_begin("^\\s*RegisterAction[0-9]*<.*>\\([A-Za-z0-9_]+\\) ([A-Za-z0-9_]+) = \\{\\s*$");
  static const std::regex action_begin("^\\s*action ([A-Za-z0-9_]+)\\((.*)\\) \\{(.*)$");
  static const std::regex table_begin("^\\s*table ([A-Za-z0-9_]+) \\{\\s*$");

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
        if (name.starts_with("meta.") || name.starts_with("hdr.")) {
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
        const size_t end = block_end(lines, i);
        for (i++; i < end; i++) {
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
        add_reads_of_executed_register_actions(pending, declarations, statement);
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
    effects_t &effects     = declarations.tables[m[1].str()];
    const size_t table_end = block_end(lines, i);
    code_t text;
    for (i++; i < table_end; i++) {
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
  effects_t effects = assignment_effects(statement);
  add_reads_of_executed_register_actions(statement, declarations, effects);
  return effects;
}

// Parses the statements of a block from `i` up to the line that closes it (left at `i`).
std::vector<stmt_t> parse_block(const std::vector<code_t> &lines, size_t &i, const declarations_t &declarations,
                                const std::set<code_t> &shared_tables) {
  std::vector<stmt_t> block;
  std::vector<code_t> comments;
  while (i < lines.size()) {
    const code_t text = trim(lines[i]);
    if (text.starts_with("}")) {
      break;
    }
    if (text.empty() || text.starts_with("//")) {
      comments.push_back(lines[i]);
      i++;
      continue;
    }
    stmt_t stmt;
    stmt.comments = std::move(comments);
    comments.clear();
    if (text.back() == '{') {
      // An if / else chain (or any other block, kept in place).
      const bool chain = text.starts_with("if");
      stmt.heads.push_back(lines[i]);
      stmt.effects.reads = names_in(text);
      i++;
      while (true) {
        stmt.bodies.push_back(parse_block(lines, i, declarations, shared_tables));
        assert_or_panic(i < lines.size(), "Unbalanced block in the apply block");
        const code_t closing = trim(lines[i]);
        if (closing.starts_with("} else") && closing.back() == '{') {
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

code_t TofinoSynthesizer::name_inline_executes_of_shared_registers(const code_t &program) const {
  static const std::regex exec_call("^\\s*(regexec_[A-Za-z0-9_]+)\\(\\);\\s*$");

  std::vector<code_t> lines;
  {
    std::stringstream in(program);
    for (code_t line; std::getline(in, line);) {
      lines.push_back(line);
    }
  }

  std::map<DS_ID, size_t> places;
  for (const code_t &line : lines) {
    std::smatch m;
    if (std::regex_match(line, m, exec_call) && register_sites.contains(m[1].str())) {
      places[register_sites.at(m[1].str()).reg]++;
    }
  }
  for (const inline_execute_t &execute : inline_executes) {
    places[register_sites.at(execute.exec_action).reg]++;
  }

  // A local of the apply block is out of an action's sight.
  std::set<DS_ID> stay_inline;
  for (const inline_execute_t &execute : inline_executes) {
    const bool returns_to_local = execute.statement.find(" = ") != code_t::npos && !execute.statement.starts_with("meta.");
    if (returns_to_local) {
      stay_inline.insert(register_sites.at(execute.exec_action).reg);
    }
  }

  std::vector<code_t> actions;
  for (const inline_execute_t &execute : inline_executes) {
    const DS_ID &reg = register_sites.at(execute.exec_action).reg;
    if (places.at(reg) < 2 || stay_inline.contains(reg)) {
      continue;
    }
    const auto line = std::find_if(lines.begin(), lines.end(), [&](const code_t &l) { return trim(l) == execute.statement; });
    assert_or_panic(line != lines.end(), "A register's execute is not in the program: %s", execute.statement.c_str());
    *line = indent_of(*line) + execute.exec_action + "();";
    actions.insert(actions.end(), {"  action " + execute.exec_action + "() {", "    " + execute.statement, "  }"});
  }

  const auto control = std::find_if(lines.begin(), lines.end(), [](const code_t &l) { return l.starts_with("control Ingress("); });
  lines.insert(std::find(control, lines.end(), "  apply {"), actions.begin(), actions.end());

  std::stringstream result;
  for (const code_t &line : lines) {
    result << line << "\n";
  }
  return result.str();
}

code_t TofinoSynthesizer::one_table_per_register(const code_t &original_program) const {
  // The one table would be applied from several places, which needs long branches.
  if (!target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().tna_config.properties.long_branches) {
    return original_program;
  }
  const code_t program = name_inline_executes_of_shared_registers(original_program);

  std::vector<code_t> lines;
  {
    std::stringstream in(program);
    for (code_t line; std::getline(in, line);) {
      lines.push_back(line);
    }
  }

  // The ingress control's apply block.
  const auto control = std::find_if(lines.begin(), lines.end(), [](const code_t &l) { return l.starts_with("control Ingress("); });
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
          for (size_t p = k; p-- > 0 && trim(lines[p]).starts_with("@symmetric");) {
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
    const bool constant_index = same_index && LibCore::is_constant(first.index);
    // Indexed differently at different places, the register gets a field of its own -- shared with
    // the registers indexed like it at the same places, the words of one vector split in several
    // registers (they would otherwise copy the same value into a field each).
    std::vector<std::pair<code_t, klee::ref<klee::Expr>>> placement;
    for (const code_t &action : actions) {
      placement.emplace_back(action.substr(action.find(reg) + reg.size()), register_sites.at(action).index);
    }
    code_t field;
    if (same_index && !constant_index) {
      field = index_field_for(first.index, first.capacity);
    } else if (!same_index) {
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
      const code_t &action = actions[k];
      if (constant_index) {
        selector_of[action] = {reg, k + 1};
        site_prelude[action].push_back(selector + " = " + std::to_string(k + 1) + ";");
        continue;
      }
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
      code_t &line       = lines.at(execute_line.at(action));
      const size_t open  = line.find(".execute(");
      const size_t close = line.rfind(')');
      code_t rest        = arguments.size() > 1 ? line.substr(open + 9 + operand.size(), close - open - 9 - operand.size()) : "";
      // The sites of one table address the register alike: an action declared with an index of
      // the register's own width takes the shared field at the width the others do.
      size_t name_begin = open;
      while (name_begin > 0 && (std::isalnum(static_cast<unsigned char>(line[name_begin - 1])) || line[name_begin - 1] == '_')) {
        name_begin--;
      }
      const code_t register_action = line.substr(name_begin, open - name_begin);
      static const std::regex register_action_decl("^(\\s*RegisterAction[0-9]*<[^,]+,\\s*)bit<[0-9]+>(.*\\) ([A-Za-z0-9_]+) = \\{\\s*)$");
      for (code_t &other : lines) {
        std::smatch decl;
        if (std::regex_match(other, decl, register_action_decl) && decl[3].str() == register_action) {
          other = decl[1].str() + "bit<32>" + decl[2].str();
          break;
        }
      }
      code_t &executing   = lines.at(execute_line.at(action));
      executing           = executing.substr(0, open + 9) + "(bit<32>)" + field + rest + executing.substr(close);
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
  const auto new_control = std::find_if(rewritten.begin(), rewritten.end(), [](const code_t &l) { return l.starts_with("control Ingress("); });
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
    return original_program;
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

namespace {

bool is_name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Whole-word occurrences only: `a_1` is not in `a_10` or `x.a_1`... but is in `a_1.execute(`.
bool mentions(const code_t &text, const code_t &name) {
  for (size_t at = text.find(name); at != code_t::npos; at = text.find(name, at + 1)) {
    const bool starts = at == 0 || (!is_name_char(text[at - 1]) && text[at - 1] != '.');
    const bool ends   = at + name.size() == text.size() || !is_name_char(text[at + name.size()]);
    if (starts && ends) {
      return true;
    }
  }
  return false;
}

code_t replace_name(const code_t &text, const code_t &name, const code_t &with) {
  code_t out;
  size_t from = 0;
  for (size_t at = text.find(name); at != code_t::npos; at = text.find(name, at + 1)) {
    const bool starts = at == 0 || (!is_name_char(text[at - 1]) && text[at - 1] != '.');
    const bool ends   = at + name.size() == text.size() || !is_name_char(text[at + name.size()]);
    if (starts && ends && at >= from) {
      out += text.substr(from, at - from) + with;
      from = at + name.size();
    }
  }
  return out + text.substr(from);
}

code_t part_name(const code_t &name, u32 part) { return name + "_part" + std::to_string(part); }

struct part_index_t {
  code_t part;
  code_t entry;
};

// The index as written in an execute, cut at `entry_bits`. Only a field or a slice of one can be
// cut: the part has to be known before the register is reached.
part_index_t cut_index(const code_t &index, bits_t index_bits, bits_t entry_bits, const code_t &index_type) {
  static const std::regex cast("^\\(bit<[0-9]+>\\)\\s*(.*)$");
  static const std::regex slice("^([A-Za-z_][A-Za-z0-9_.]*)\\[([0-9]+):([0-9]+)\\]$");
  static const std::regex field("^[A-Za-z_][A-Za-z0-9_.]*$");

  code_t bare = trim(index);
  std::smatch m;
  if (std::regex_match(bare, m, cast)) {
    bare = trim(m[1].str());
  }
  while (bare.size() > 2 && bare.front() == '(' && bare.back() == ')') {
    bare = trim(bare.substr(1, bare.size() - 2));
  }

  code_t base;
  bits_t low = 0;
  if (std::regex_match(bare, m, slice)) {
    base = m[1].str();
    low  = static_cast<bits_t>(std::stoul(m[3].str()));
    assert_or_panic(std::stoul(m[2].str()) - low + 1 >= index_bits, "Index %s is too narrow for a register in parts", index.c_str());
  } else if (std::regex_match(bare, field)) {
    base = bare;
  } else {
    panic("A register in parts needs a field as its index, not: %s", index.c_str());
  }

  const auto bits = [&](bits_t high, bits_t lowest) { return base + "[" + std::to_string(low + high) + ":" + std::to_string(low + lowest) + "]"; };
  return {bits(index_bits - 1, entry_bits), "(" + index_type + ")" + bits(entry_bits - 1, 0)};
}

std::vector<code_t> choose_part(const code_t &indent, const code_t &part_bits, u32 parts, const std::function<code_t(u32)> &statement) {
  std::vector<code_t> out;
  for (u32 part = 0; part < parts; part++) {
    const code_t opening =
        part + 1 == parts ? "} else {" : (part == 0 ? "" : "} else ") + code_t("if (") + part_bits + " == " + std::to_string(part) + ") {";
    out.push_back(indent + opening);
    out.push_back(indent + "  " + statement(part));
  }
  out.push_back(indent + "}");
  return out;
}

} // namespace

code_t TofinoSynthesizer::split_registers_into_parts(const code_t &program) const {
  if (registers_in_parts.empty()) {
    return program;
  }

  std::vector<code_t> lines;
  {
    std::stringstream in(program);
    for (code_t line; std::getline(in, line);) {
      lines.push_back(line);
    }
  }

  struct split_t {
    u32 parts;
    code_t part_bits; // Empty for a register or one of its actions: the index is at each execute.
  };
  std::map<code_t, split_t> split;                       // Registers, their actions, and the actions and tables running them.
  std::map<code_t, std::pair<bits_t, bits_t>> index_cut; // RegisterAction -> index bits, entry bits.
  std::map<code_t, code_t> index_type;                   // RegisterAction -> its index type.

  const auto copy_per_part = [&](std::vector<code_t> &out, size_t begin, size_t end, u32 parts,
                                 const std::function<code_t(const code_t &, u32)> &rewrite) {
    for (u32 part = 0; part < parts; part++) {
      for (size_t i = begin; i <= end; i++) {
        out.push_back(rewrite(lines[i], part));
      }
    }
  };
  const auto rename_all = [&](code_t line, u32 part) {
    for (const auto &[name, _] : split) {
      line = replace_name(line, name, part_name(name, part));
    }
    return line;
  };
  struct execute_t {
    code_t action;
    code_t index;
    part_index_t cut;
  };
  const auto execute_on = [&](const code_t &line) -> std::optional<execute_t> {
    for (const auto &[action, cut] : index_cut) {
      const code_t call = action + ".execute(";
      const size_t at   = line.find(call);
      if (at == code_t::npos || !mentions(line, action)) {
        continue;
      }
      size_t close = at + call.size();
      for (int depth = 1; close < line.size(); close++) {
        depth += line[close] == '(' ? 1 : line[close] == ')' ? -1 : 0;
        if (depth == 0) {
          break;
        }
      }
      assert_or_panic(close < line.size(), "A register in parts is executed over several lines: %s", line.c_str());
      const std::vector<code_t> arguments = split_arguments(line.substr(at + call.size(), close - at - call.size()));
      assert_or_panic(!arguments.empty(), "A register in parts is executed without an index: %s", line.c_str());
      return execute_t{action, arguments[0], cut_index(arguments[0], cut.first, cut.second, index_type.at(action))};
    }
    return std::nullopt;
  };
  const auto with_entry_index = [&](const code_t &line, const execute_t &execute) {
    const size_t at = line.find(".execute(" + execute.index);
    code_t out      = line;
    out.replace(at + 9, execute.index.size(), execute.cut.entry);
    return out;
  };

  static const std::regex register_decl("^(\\s*Register<.*>\\()([0-9]+)((?:, [^)]*)?\\) )([A-Za-z0-9_]+);\\s*$");
  static const std::regex register_action(
      "^\\s*RegisterAction[0-9]*<[^,]+,\\s*(bit<[0-9]+>|[A-Za-z0-9_]+)[,>].*\\(([A-Za-z0-9_]+)\\) ([A-Za-z0-9_]+) = \\{\\s*$");
  {
    std::vector<code_t> out;
    for (size_t i = 0; i < lines.size(); i++) {
      std::smatch m;
      if (std::regex_match(lines[i], m, register_decl) && registers_in_parts.contains(m[4].str())) {
        const register_parts_t &parts = registers_in_parts.at(m[4].str());
        const u32 count               = (parts.capacity + parts.part_capacity - 1) / parts.part_capacity;
        split[m[4].str()]             = {count, ""};
        for (u32 part = 0; part < count; part++) {
          const u32 entries = std::min(parts.part_capacity, parts.capacity - part * parts.part_capacity);
          out.push_back(m[1].str() + std::to_string(entries) + m[3].str() + part_name(m[4].str(), part) + ";");
        }
        continue;
      }
      if (std::regex_match(lines[i], m, register_action) && split.contains(m[2].str())) {
        const register_parts_t &parts = registers_in_parts.at(m[2].str());
        bits_t index_bits = 0, entry_bits = 0;
        while ((1ull << index_bits) < parts.capacity) {
          index_bits++;
        }
        while ((1ull << entry_bits) < parts.part_capacity) {
          entry_bits++;
        }
        const code_t action = m[3].str();
        const u32 count     = split.at(m[2].str()).parts;
        split[action]       = {count, ""};
        index_cut[action]   = {index_bits, entry_bits};
        index_type[action]  = trim(m[1].str());
        const size_t end    = block_end(lines, i);
        copy_per_part(out, i, end, count, rename_all);
        i = end;
        continue;
      }
      out.push_back(lines[i]);
    }
    lines = out;
  }

  static const std::regex action_decl("^\\s*action ([A-Za-z0-9_]+)\\(\\) \\{\\s*$");
  static const std::regex table_decl("^\\s*table ([A-Za-z0-9_]+) \\{\\s*$");
  {
    std::vector<code_t> out;
    for (size_t i = 0; i < lines.size(); i++) {
      std::smatch m;
      if (std::regex_match(lines[i], m, action_decl)) {
        const size_t end = block_end(lines, i);
        std::optional<execute_t> execute;
        for (size_t j = i + 1; j < end; j++) {
          if (const auto found = execute_on(lines[j])) {
            assert_or_panic(!execute, "Action %s executes two registers in parts", m[1].str().c_str());
            execute = found;
          }
        }
        if (execute) {
          const u32 count     = split.at(execute->action).parts;
          const code_t action = m[1].str();
          copy_per_part(out, i, end, count, [&](const code_t &line, u32 part) {
            const code_t entry_indexed = execute_on(line) ? with_entry_index(line, *execute) : line;
            return replace_name(rename_all(entry_indexed, part), action, part_name(action, part));
          });
          split[action] = {count, execute->cut.part};
          i             = end;
          continue;
        }
      }
      if (std::regex_match(lines[i], m, table_decl)) {
        const size_t end = block_end(lines, i);
        std::optional<split_t> runs;
        bool installed_at_run_time = false;
        bool has_key               = false;
        bool has_entries           = false;
        for (size_t j = i + 1; j < end; j++) {
          has_key |= trim(lines[j]).starts_with("key");
          has_entries |= trim(lines[j]).starts_with("const entries");
          for (const auto &[name, how] : split) {
            if (!how.part_bits.empty() && mentions(lines[j], name)) {
              assert_or_panic(!runs || runs->part_bits == how.part_bits, "Table %s runs a register in parts at two indexes", m[1].str().c_str());
              runs = how;
            }
          }
        }
        installed_at_run_time = has_key && !has_entries;
        if (runs) {
          const code_t table = m[1].str();
          // A copy per part of a table the controller fills would need its entries in each.
          assert_or_panic(!installed_at_run_time, "Table %s is filled at run time and runs a register in parts", table.c_str());
          copy_per_part(out, i, end, runs->parts,
                        [&](const code_t &line, u32 part) { return replace_name(rename_all(line, part), table, part_name(table, part)); });
          split[table] = *runs;
          i            = end;
          continue;
        }
      }
      out.push_back(lines[i]);
    }
    lines = out;
  }

  static const std::regex call_stmt("^(\\s*)([A-Za-z0-9_]+)\\(\\);\\s*$");
  static const std::regex apply_stmt("^(\\s*)([A-Za-z0-9_]+)\\.apply\\(\\);\\s*$");
  static const std::regex declaration("^(\\s*)((?:bit<[0-9]+>|bool) [A-Za-z0-9_]+) = (.*)$");
  std::vector<code_t> out;

  // The bits that name the part, as the condition tests them. Bits of a metadata field go through
  // a variable of their own, written by an action: bf-p4c replaces a field assigned in the apply
  // block by the expression assigned to it, and rejects a condition on a slice of that expression
  // ("condition expression too complex").
  static const std::regex bits_of("^(.*)\\[([0-9]+):([0-9]+)\\]$");
  size_t control_body    = 0; // Where the current control's declarations begin, in `out`.
  bool in_control_header = false;
  std::vector<std::pair<size_t, std::vector<code_t>>> picks; // Declarations, by where they go in `out`.
  std::map<std::pair<size_t, code_t>, code_t> pick_of;       // (control, bits) -> the variable.
  const auto tested_bits = [&](const code_t &indent, const code_t &part_bits) {
    if (!part_bits.starts_with("meta.")) {
      return part_bits;
    }
    const auto key = std::make_pair(control_body, part_bits);
    if (!pick_of.contains(key)) {
      std::smatch bits;
      assert_or_panic(std::regex_match(part_bits, bits, bits_of), "The part of an index is a slice of it: %s", part_bits.c_str());
      const code_t variable = "register_part_" + std::to_string(pick_of.size());
      const bits_t width    = static_cast<bits_t>(std::stoul(bits[2].str()) - std::stoul(bits[3].str()) + 1);
      picks.push_back({control_body,
                       {"  bit<" + std::to_string(width) + "> " + variable + ";", "  action pick_" + variable + "() {",
                        "    " + variable + " = " + part_bits + ";", "  }"}});
      pick_of[key] = variable;
    }
    out.push_back(indent + "pick_" + pick_of.at(key) + "();");
    return pick_of.at(key);
  };

  for (const code_t &line : lines) {
    if (line.starts_with("control ")) {
      in_control_header = true;
    }
    if (in_control_header && !trim(line).empty() && trim(line).back() == '{') {
      in_control_header = false;
      out.push_back(line);
      control_body = out.size();
      continue;
    }
    std::smatch m;
    const bool calls = std::regex_match(line, m, call_stmt) || std::regex_match(line, m, apply_stmt);
    if (calls && split.contains(m[2].str()) && !split.at(m[2].str()).part_bits.empty()) {
      const split_t &how               = split.at(m[2].str());
      const code_t name                = m[2].str();
      const code_t indent              = m[1].str();
      const std::vector<code_t> chosen = choose_part(indent, tested_bits(indent, how.part_bits), how.parts,
                                                     [&](u32 part) { return trim(replace_name(line, name, part_name(name, part))); });
      out.insert(out.end(), chosen.begin(), chosen.end());
      continue;
    }
    if (const auto execute = execute_on(line)) {
      const code_t text = trim(line);
      assert_or_panic(text.back() == ';' && !text.starts_with("if") && !text.starts_with("}"),
                      "A register in parts is executed inside a condition: %s", line.c_str());
      code_t statement    = with_entry_index(line, *execute);
      const code_t indent = indent_of(line);
      if (std::regex_match(statement, m, declaration)) {
        out.push_back(indent + m[2].str() + ";");
        statement = indent + m[2].str().substr(m[2].str().find(' ') + 1) + " = " + m[3].str();
      }
      const std::vector<code_t> chosen = choose_part(indent, tested_bits(indent, execute->cut.part), split.at(execute->action).parts,
                                                     [&](u32 part) { return trim(rename_all(statement, part)); });
      out.insert(out.end(), chosen.begin(), chosen.end());
      continue;
    }
    out.push_back(line);
  }
  for (auto pick = picks.rbegin(); pick != picks.rend(); ++pick) {
    out.insert(out.begin() + pick->first, pick->second.begin(), pick->second.end());
  }

  std::stringstream result;
  for (const code_t &line : out) {
    for (const auto &[name, _] : split) {
      assert_or_panic(!mentions(line, name), "A register in parts is used in a way that cannot be split (%s): %s", name.c_str(), line.c_str());
    }
    result << line << "\n";
  }
  return result.str();
}

namespace {

bool is_local_declaration(const stmt_t &stmt) {
  static const std::regex declaration("^(?:bit<[0-9]+>|int<[0-9]+>|bool) .*$");
  return !stmt.compound() && std::regex_match(trim(stmt.line), declaration);
}

bool declares_local(const stmt_t &stmt) {
  return is_local_declaration(stmt) || std::any_of(stmt.bodies.begin(), stmt.bodies.end(), [](const std::vector<stmt_t> &body) {
           return std::any_of(body.begin(), body.end(), declares_local);
         });
}

bool looks_up(const stmt_t &stmt) {
  static const std::regex lookup("^.*(?:_execute|\\.apply)\\(\\).*$");
  if (!stmt.compound()) {
    return std::regex_match(trim(stmt.line), lookup);
  }
  return std::any_of(stmt.bodies.begin(), stmt.bodies.end(),
                     [](const std::vector<stmt_t> &body) { return std::any_of(body.begin(), body.end(), looks_up); });
}

size_t count_statements_to_lift(const std::vector<stmt_t> &body, const effects_t &passed, const std::set<code_t> &conditions) {
  size_t count = 0;
  while (count < body.size() && !is_comment_only(body[count]) && !declares_local(body[count]) && !depends(passed, body[count].effects) &&
         !touches(body[count].effects.writes, conditions)) {
    count++;
  }
  while (count > 0 && !looks_up(body[count - 1])) {
    count--;
  }
  return count;
}

stmt_t split_leading_statements(stmt_t &chain, const std::vector<size_t> &statements_per_body, const std::set<code_t> &conditions) {
  stmt_t ahead;
  ahead.heads         = chain.heads;
  ahead.close         = chain.close;
  ahead.effects.reads = conditions;
  effects_t remaining_effects;
  remaining_effects.reads = conditions;

  for (size_t a = 0; a < statements_per_body.size(); a++) {
    std::vector<stmt_t> &body = chain.bodies[a];
    ahead.bodies.emplace_back(body.begin(), body.begin() + statements_per_body[a]);
    body.erase(body.begin(), body.begin() + statements_per_body[a]);
    for (const stmt_t &stmt : ahead.bodies.back()) {
      ahead.effects.add(stmt.effects);
    }
    for (const stmt_t &stmt : body) {
      remaining_effects.add(stmt.effects);
    }
  }
  chain.effects = remaining_effects;
  return ahead;
}

void lift_lookups(std::vector<stmt_t> &block) {
  for (stmt_t &stmt : block) {
    for (std::vector<stmt_t> &body : stmt.bodies) {
      lift_lookups(body);
    }
  }

  for (size_t k = 1; k < block.size(); k++) {
    if (!block[k].compound()) {
      continue;
    }
    std::set<code_t> conditions;
    for (const code_t &head : block[k].heads) {
      conditions.merge(names_in(trim(head)));
    }
    for (size_t first = 0; first < k; first++) {
      effects_t passed;
      for (size_t i = first; i < k; i++) {
        passed.add(block[i].effects);
      }
      if (passed.barrier || touches(passed.writes, conditions)) {
        continue;
      }
      std::vector<size_t> statements_to_lift;
      for (const std::vector<stmt_t> &body : block[k].bodies) {
        statements_to_lift.push_back(count_statements_to_lift(body, passed, conditions));
      }
      if (std::all_of(statements_to_lift.begin(), statements_to_lift.end(), [](size_t count) { return count == 0; })) {
        continue;
      }

      const stmt_t ahead = split_leading_statements(block[k], statements_to_lift, conditions);
      block.insert(block.begin() + first, ahead);
      k++;
      break;
    }
  }
}

} // namespace

code_t TofinoSynthesizer::move_lookups_ahead_of_independent_statements(const code_t &program) const {
  // Without long branches bf-p4c places a table in no earlier stage than the tables written ahead of it.
  if (target_ep->get_ctx().get_target_ctx<TofinoContext>()->get_tna().tna_config.properties.long_branches) {
    return program;
  }
  std::vector<code_t> lines;
  {
    std::stringstream in(program);
    for (code_t line; std::getline(in, line);) {
      lines.push_back(line);
    }
  }
  const auto control = std::find_if(lines.begin(), lines.end(), [](const code_t &l) { return l.starts_with("control Ingress("); });
  const auto apply   = std::find(control, lines.end(), "  apply {");
  if (apply == lines.end()) {
    return program;
  }
  const size_t begin                = apply - lines.begin();
  size_t end                        = begin + 1;
  const declarations_t declarations = read_declarations(lines);
  std::vector<stmt_t> block         = parse_block(lines, end, declarations, {});
  lift_lookups(block);

  std::vector<code_t> out(lines.begin(), lines.begin() + begin + 1);
  write_block(block, out);
  out.insert(out.end(), lines.begin() + end, lines.end());
  std::stringstream result;
  for (const code_t &line : out) {
    result << line << "\n";
  }
  return result.str();
}

namespace {

struct arm_t {
  size_t chain;
  size_t arm;
};
using arms_t = std::vector<arm_t>;

bool are_exclusive(const arms_t &a, const arms_t &b) {
  for (size_t i = 0; i < std::min(a.size(), b.size()); i++) {
    if (a[i].chain != b[i].chain) {
      return false;
    }
    if (a[i].arm != b[i].arm) {
      return true;
    }
  }
  return false;
}

void find_uses(const std::vector<stmt_t> &block, const arms_t &arms, size_t &chains, std::map<code_t, std::vector<arms_t>> &uses) {
  for (const stmt_t &stmt : block) {
    std::set<code_t> names;
    if (stmt.compound()) {
      const size_t chain = chains++;
      for (size_t arm = 0; arm < stmt.bodies.size(); arm++) {
        names.merge(names_in(stmt.heads[arm]));
        arms_t inner = arms;
        inner.push_back({chain, arm});
        find_uses(stmt.bodies[arm], inner, chains, uses);
      }
    } else {
      names = names_in(stmt.line);
      names.insert(stmt.effects.reads.begin(), stmt.effects.reads.end());
      names.insert(stmt.effects.writes.begin(), stmt.effects.writes.end());
    }
    for (const code_t &name : names) {
      uses[name].push_back(arms);
    }
  }
}

} // namespace

code_t TofinoSynthesizer::share_fields_of_exclusive_paths(const code_t &program) {
  // bf-p4c may not end on a group of linked fields that nearly fills a PHV container group.
  const linked_words_t linked = find_linked_words(program);

  std::vector<code_t> lines;
  {
    std::stringstream in(program);
    for (code_t line; std::getline(in, line);) {
      lines.push_back(line);
    }
  }
  const auto control = std::find_if(lines.begin(), lines.end(), [](const code_t &l) { return l.starts_with("control Ingress("); });
  const auto apply   = std::find(control, lines.end(), "  apply {");
  assert_or_panic(apply != lines.end(), "The program has no ingress apply block");
  const size_t control_begin        = control - lines.begin();
  size_t end                        = apply - lines.begin() + 1;
  const declarations_t declarations = read_declarations(lines);
  const std::vector<stmt_t> block   = parse_block(lines, end, declarations, {});

  std::map<code_t, std::vector<arms_t>> uses;
  size_t chains = 0;
  find_uses(block, {}, chains, uses);

  std::set<code_t> named_elsewhere;
  for (size_t i = 0; i < lines.size(); i++) {
    if (i < control_begin || i > end) {
      named_elsewhere.merge(names_in(lines[i]));
    }
  }

  std::vector<std::vector<code_t>> shared_fields;
  std::map<code_t, code_t> replaced_by;
  for (const code_t &word : linked.words) {
    if (!word.starts_with("meta.") || !linked.computed_groups.contains(linked.group_of.at(word)) || named_elsewhere.contains(word) ||
        !uses.contains(word)) {
      continue;
    }
    const auto excludes = [&](const code_t &other) {
      return std::all_of(uses.at(word).begin(), uses.at(word).end(), [&](const arms_t &a) {
        return std::all_of(uses.at(other).begin(), uses.at(other).end(), [&](const arms_t &b) { return are_exclusive(a, b); });
      });
    };
    const auto shared_it = std::find_if(shared_fields.begin(), shared_fields.end(), [&](const std::vector<code_t> &sharing) {
      return linked.group_of.at(sharing.front()) == linked.group_of.at(word) && std::all_of(sharing.begin(), sharing.end(), excludes);
    });
    if (shared_it == shared_fields.end()) {
      shared_fields.push_back({word});
      continue;
    }
    shared_it->push_back(word);
    replaced_by.insert({word, shared_it->front()});
  }
  if (replaced_by.empty()) {
    return program;
  }

  static const std::regex declaration("^\\s*bit<[0-9]+>\\s+([A-Za-z0-9_]+);.*$");
  std::stringstream result;
  bool in_metadata = false;
  for (const code_t &line : lines) {
    std::smatch m;
    in_metadata = line.starts_with("struct synapse_ingress_metadata_t {") || (in_metadata && !line.starts_with("}"));
    if (in_metadata && std::regex_match(line, m, declaration) && replaced_by.contains("meta." + m[1].str())) {
      continue;
    }
    code_t replaced = line;
    if (line.find("meta.") != code_t::npos) {
      for (const auto &[name, with] : replaced_by) {
        replaced = replace_name(replaced, name, with);
      }
    }
    result << replaced << "\n";
  }
  return result.str();
}

} // namespace Tofino
} // namespace LibSynapse
