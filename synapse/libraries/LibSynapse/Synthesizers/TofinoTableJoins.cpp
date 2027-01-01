#include <LibSynapse/Synthesizers/TofinoSynthesizer.h>
#include <LibCore/Debug.h>
#include <LibCore/Strings.h>

#include <algorithm>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>

namespace LibSynapse {
namespace Tofino {

using LibCore::trim;

namespace {

constexpr int PATH_FIELD_BITS = 8;

using code_t = std::string;

struct stmt_t {
  std::vector<code_t> comments;
  code_t line;
  std::vector<code_t> heads;
  std::vector<std::vector<stmt_t>> bodies;

  bool compound() const { return !heads.empty(); }
  bool empty() const { return line.empty() && !compound(); }
};

using block_t = std::vector<stmt_t>;

block_t parse_block(const std::vector<code_t> &lines, size_t &i) {
  block_t block;
  std::vector<code_t> comments;
  while (i < lines.size()) {
    const code_t text = trim(lines[i]);
    if (text.starts_with("}")) {
      break;
    }
    if (text.empty() || text.starts_with("//")) {
      comments.push_back(text);
      i++;
      continue;
    }
    stmt_t stmt;
    stmt.comments = std::move(comments);
    comments.clear();
    if (text.back() == '{') {
      stmt.heads.push_back(text);
      i++;
      while (true) {
        stmt.bodies.push_back(parse_block(lines, i));
        assert_or_panic(i < lines.size(), "Unbalanced block in the apply block");
        const code_t closing = trim(lines[i]);
        i++;
        if (closing.starts_with("} else") && closing.back() == '{') {
          stmt.heads.push_back(closing);
          continue;
        }
        break;
      }
    } else {
      stmt.line = text;
      i++;
    }
    block.push_back(std::move(stmt));
  }
  if (!comments.empty()) {
    stmt_t stmt;
    stmt.comments = std::move(comments);
    block.push_back(std::move(stmt));
  }
  return block;
}

void write_block(const block_t &block, const code_t &indent, std::vector<code_t> &out) {
  for (const stmt_t &stmt : block) {
    for (const code_t &comment : stmt.comments) {
      out.push_back(comment.empty() ? comment : indent + comment);
    }
    if (stmt.compound()) {
      for (size_t k = 0; k < stmt.heads.size(); k++) {
        out.push_back(indent + stmt.heads[k]);
        write_block(stmt.bodies[k], indent + "  ", out);
      }
      out.push_back(indent + "}");
    } else if (!stmt.line.empty()) {
      out.push_back(indent + stmt.line);
    }
  }
}

stmt_t make_statement(const code_t &line) {
  stmt_t stmt;
  stmt.line = line;
  return stmt;
}

std::optional<code_t> get_applied_table(const stmt_t &stmt) {
  static const std::regex apply("^([A-Za-z0-9_]+)\\.apply\\(\\);$");
  std::smatch m;
  if (!stmt.compound() && std::regex_match(stmt.line, m, apply)) {
    return m[1].str();
  }
  return {};
}

void count_applications(const block_t &block, std::map<code_t, size_t> &applications_per_table, std::vector<code_t> &tables_in_first_use_order) {
  for (const stmt_t &stmt : block) {
    if (const std::optional<code_t> table = get_applied_table(stmt)) {
      if (applications_per_table[*table]++ == 0) {
        tables_in_first_use_order.push_back(*table);
      }
    }
    for (const block_t &body : stmt.bodies) {
      count_applications(body, applications_per_table, tables_in_first_use_order);
    }
  }
}

bool applies(const stmt_t &stmt, const std::set<code_t> &tables) {
  if (const std::optional<code_t> table = get_applied_table(stmt)) {
    return tables.contains(*table);
  }
  return std::any_of(stmt.bodies.begin(), stmt.bodies.end(), [&](const block_t &body) {
    return std::any_of(body.begin(), body.end(), [&](const stmt_t &inner) { return applies(inner, tables); });
  });
}

bool applies(const block_t &block, const std::set<code_t> &tables) {
  return std::any_of(block.begin(), block.end(), [&](const stmt_t &stmt) { return applies(stmt, tables); });
}

std::vector<code_t> get_tables_applied_with(const block_t &block, const code_t &table) {
  for (size_t k = 0; k < block.size(); k++) {
    if (get_applied_table(block[k]) == table) {
      size_t first = k;
      while (first > 0 && get_applied_table(block[first - 1])) {
        first--;
      }
      std::vector<code_t> run;
      for (size_t j = first; j < block.size() && get_applied_table(block[j]); j++) {
        run.push_back(*get_applied_table(block[j]));
      }
      return run;
    }
    for (const block_t &body : block[k].bodies) {
      const std::vector<code_t> run = get_tables_applied_with(body, table);
      if (!run.empty()) {
        return run;
      }
    }
  }
  return {};
}

struct join_t {
  code_t path_field;
  std::vector<code_t> tables_in_order;
  std::set<code_t> tables;
  std::vector<block_t> after_table;
};

void cut_at_tables(block_t &block, join_t &join) {
  for (size_t k = 0; k < block.size(); k++) {
    const std::optional<code_t> table = get_applied_table(block[k]);
    if (table && join.tables.contains(*table)) {
      size_t end = k;
      while (end < block.size() && get_applied_table(block[end]) && join.tables.contains(*get_applied_table(block[end]))) {
        end++;
      }
      block_t rest(block.begin() + end, block.end());
      assert_or_panic(!applies(rest, join.tables), "A path applies table %s twice", table->c_str());
      join.after_table.push_back(std::move(rest));
      block.erase(block.begin() + k, block.end());
      block.push_back(make_statement(join.path_field + " = " + std::to_string(join.after_table.size()) + ";"));
      return;
    }
    if (!block[k].compound() || !applies(block[k], join.tables)) {
      continue;
    }
    const size_t paths_before = join.after_table.size();
    for (block_t &body : block[k].bodies) {
      cut_at_tables(body, join);
    }
    block_t rest(block.begin() + k + 1, block.end());
    assert_or_panic(!applies(rest, join.tables), "A path applies table %s twice", join.tables.begin()->c_str());
    block.erase(block.begin() + k + 1, block.end());
    const bool runs_something = std::any_of(rest.begin(), rest.end(), [](const stmt_t &stmt) { return !stmt.empty(); });
    if (runs_something) {
      for (size_t path = paths_before; path < join.after_table.size(); path++) {
        join.after_table[path].insert(join.after_table[path].end(), rest.begin(), rest.end());
      }
      stmt_t other_paths;
      other_paths.heads.push_back("if (" + join.path_field + " == 0) {");
      other_paths.bodies.push_back(std::move(rest));
      block.push_back(std::move(other_paths));
    }
    return;
  }
}

void hoist_locals(block_t &block, std::vector<code_t> &declarations) {
  static const std::regex declaration("^((?:bit<[0-9]+>|int<[0-9]+>|bool) ([A-Za-z0-9_]+))(?: = (.*))?;$");
  for (stmt_t &stmt : block) {
    std::smatch m;
    if (!stmt.compound() && std::regex_match(stmt.line, m, declaration)) {
      declarations.push_back(m[1].str() + ";");
      stmt.line = m[3].matched ? m[2].str() + " = " + m[3].str() + ";" : "";
    }
    for (block_t &body : stmt.bodies) {
      hoist_locals(body, declarations);
    }
  }
}

void join_paths(block_t &block, join_t &join) {
  std::vector<size_t> holders;
  for (size_t k = 0; k < block.size(); k++) {
    if (applies(block[k], join.tables)) {
      holders.push_back(k);
    }
  }
  assert_or_panic(holders.size() == 1 && block[holders[0]].compound(), "Table %s is applied from statements that follow one another",
                  join.tables.begin()->c_str());
  stmt_t &holder = block[holders[0]];

  std::vector<size_t> bodies;
  for (size_t b = 0; b < holder.bodies.size(); b++) {
    if (applies(holder.bodies[b], join.tables)) {
      bodies.push_back(b);
    }
  }
  if (bodies.size() == 1) {
    join_paths(holder.bodies[bodies[0]], join);
    return;
  }

  std::vector<code_t> declarations;
  hoist_locals(holder.bodies.front(), declarations);
  for (size_t b = 1; b < holder.bodies.size(); b++) {
    hoist_locals(holder.bodies[b], declarations);
  }
  for (block_t &body : holder.bodies) {
    cut_at_tables(body, join);
  }

  block_t joined;
  for (const code_t &declaration : declarations) {
    joined.push_back(make_statement(declaration));
  }
  joined.push_back(make_statement(join.path_field + " = 0;"));
  joined.push_back(std::move(holder));

  stmt_t tables;
  tables.heads.push_back("if (" + join.path_field + " != 0) {");
  tables.bodies.emplace_back();
  for (const code_t &table : join.tables_in_order) {
    tables.bodies.back().push_back(make_statement(table + ".apply();"));
  }
  joined.push_back(std::move(tables));

  stmt_t paths;
  for (size_t path = 0; path < join.after_table.size(); path++) {
    const block_t &after = join.after_table[path];
    if (std::all_of(after.begin(), after.end(), [](const stmt_t &stmt) { return stmt.empty(); })) {
      continue;
    }
    paths.heads.push_back(code_t(paths.heads.empty() ? "if (" : "} else if (") + join.path_field + " == " + std::to_string(path + 1) + ") {");
    paths.bodies.push_back(after);
  }
  if (paths.compound()) {
    joined.push_back(std::move(paths));
  }

  block.erase(block.begin() + holders[0]);
  block.insert(block.begin() + holders[0], joined.begin(), joined.end());
}

} // namespace

code_t TofinoSynthesizer::apply_each_table_once(const code_t &program) const {
  // Without long branches a table cannot be applied from paths that go on differently.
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
  if (control == lines.end()) {
    return program;
  }
  const auto apply_it = std::find(control, lines.end(), "  apply {");
  if (apply_it == lines.end()) {
    return program;
  }
  const size_t apply_begin = apply_it - lines.begin();
  size_t apply_end         = apply_begin + 1;
  block_t block            = parse_block(lines, apply_end);

  std::vector<code_t> path_fields;
  while (true) {
    std::map<code_t, size_t> applications_per_table;
    std::vector<code_t> tables_in_first_use_order;
    count_applications(block, applications_per_table, tables_in_first_use_order);
    const auto table_applied_more_than_once =
        std::find_if(tables_in_first_use_order.begin(), tables_in_first_use_order.end(),
                     [&applications_per_table](const code_t &table) { return applications_per_table.at(table) > 1; });
    if (table_applied_more_than_once == tables_in_first_use_order.end()) {
      break;
    }

    join_t join;
    const code_t path_field_name = "table_path_" + std::to_string(path_fields.size());
    join.path_field              = "meta." + path_field_name;
    join.tables_in_order         = get_tables_applied_with(block, *table_applied_more_than_once);
    join.tables.insert(join.tables_in_order.begin(), join.tables_in_order.end());
    for (const code_t &table : join.tables_in_order) {
      assert_or_panic(applications_per_table.at(table) == applications_per_table.at(*table_applied_more_than_once),
                      "Tables %s and %s are not applied together everywhere", table.c_str(), table_applied_more_than_once->c_str());
    }
    path_fields.push_back(path_field_name);
    join_paths(block, join);
  }
  if (path_fields.empty()) {
    return program;
  }

  std::vector<code_t> out(lines.begin(), lines.begin() + apply_begin + 1);
  write_block(block, "    ", out);
  out.insert(out.end(), lines.begin() + apply_end, lines.end());

  const auto metadata = std::find(out.begin(), out.end(), "struct synapse_ingress_metadata_t {");
  assert_or_panic(metadata != out.end(), "The program has no ingress metadata");
  std::vector<code_t> fields;
  for (const code_t &field : path_fields) {
    fields.push_back("  bit<" + std::to_string(PATH_FIELD_BITS) + "> " + field + ";");
  }
  out.insert(metadata + 1, fields.begin(), fields.end());

  std::stringstream result;
  for (const code_t &line : out) {
    result << line << "\n";
  }
  return result.str();
}

} // namespace Tofino
} // namespace LibSynapse
