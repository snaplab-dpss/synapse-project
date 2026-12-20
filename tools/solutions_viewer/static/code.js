import { Cursor, bindFinder, clear, element, fetchText } from "./common.js";

const words = (text) => new Set(text.split(" "));
// Each language's own keywords: a name one language reserves is a plain name in the other. Those that steer control
// flow are told apart, as editors do.
const LANGUAGES = {
  p4: {
    keywords: words(
      "abstract action actions bit bool const control entries enum error extern false header header_union in inout int key list match_kind out package parser " +
        "priority state string struct table this true tuple type typedef value_set varbit void",
    ),
    control: words("apply default else exit if return select switch transition"),
  },
  controller: {
    keywords: words(
      "auto bool char class const constexpr const_cast decltype double dynamic_cast enum explicit extern false float friend inline int long mutable namespace noexcept " +
        "nullptr operator private protected public reinterpret_cast short signed sizeof static static_assert static_cast struct template this true typedef typename union " +
        "unsigned virtual void volatile",
    ),
    control: words("break case catch continue default delete do else for goto if new return switch throw try using while"),
  },
};
// The fixed-width integer types both languages' code uses.
const INTEGER_TYPE = /^(?:u?int\d+_t|size_t|ssize_t|[ui]\d+)$/;
// A comment, a string, a number (P4's may carry a width, as in 8w0), an annotation, or a name.
const TOKENS = /(\/\/.*|\/\*.*?\*\/)|("(?:[^"\\]|\\.)*")|\b((?:\d+[ws])?(?:0x[0-9a-fA-F]+|\d+))\b|(@\w+)|\b([A-Za-z_]\w*)\b/g;
// A preprocessor line: its directive, and what an #include names.
const DIRECTIVE = /^(\s*#\s*\w+)(\s*<[^>]*>)?/;
// A type the file declares: the last name before the declaration's body, parameters or end.
const DECLARATION = /\b(?:header|header_union|struct|class|enum|typedef|control|parser)\b[^;{(=]*?\b([A-Za-z_]\w*)\s*[{(;]/g;
// Must match the line-number gutter (padding-left) and tab-size of .code in style.css.
const GUTTER_CHARS = 7;
const TAB_CHARS = 2;

function getDeclaredTypes(lines) {
  return new Set([...lines.join("\n").replace(/\/\/.*/g, "").matchAll(DECLARATION)].map((match) => match[1]));
}

// What a name is, from the name itself and what is around it: generated code is regular enough for that.
function classifyName(name, before, after, language, types) {
  if (language.control.has(name)) {
    return "kc";
  }
  if (language.keywords.has(name)) {
    return "k";
  }
  if (/(?:\.|->)\s*$/.test(before)) {
    return /^\s*\(/.test(after) ? "f" : "v";
  }
  if (types.has(name) || INTEGER_TYPE.test(name) || /_t$/.test(name) || /^[A-Z](?=\w*[a-z])\w*$/.test(name) || /^\s*::/.test(after)) {
    return "t";
  }
  if (/^\s*\(/.test(after)) {
    return "f";
  }
  return /^[A-Z][A-Z0-9_]+$/.test(name) ? "e" : "v";
}

function highlightLine(text, language, types) {
  if (!language) {
    return [text];
  }
  const parts = [];
  const directive = text.match(DIRECTIVE);
  if (directive) {
    parts.push(element("span", { class: "p" }, directive[1]), ...(directive[2] ? [element("span", { class: "s" }, directive[2])] : []));
    text = text.slice(directive[0].length);
  }
  let end = 0;
  for (const match of text.matchAll(TOKENS)) {
    const [token, comment, string, number, annotation, name] = match;
    const after = text.slice(match.index + token.length);
    const style = comment ? "c" : string ? "s" : number ? "n" : annotation ? "t" : classifyName(name, text.slice(0, match.index), after, language, types);
    parts.push(text.slice(end, match.index), element("span", { class: style }, token));
    end = match.index + token.length;
  }
  parts.push(text.slice(end));
  return parts;
}

// The code fills the page, under the bar that finds in it.
export async function openCode(page, tools, solution, kind, target) {
  clear(page, element("p", { class: "notice" }, "Loading…"));
  const url = `api/solutions/${encodeURIComponent(solution.name)}/file/${kind}`;
  const lines = (await fetchText(url)).replace(/\n$/, "").split("\n");
  const types = getDeclaredTypes(lines);
  const rows = lines.map((line) => element("div", {}, ...highlightLine(line, LANGUAGES[kind], types)));
  const code = element("pre", { class: "code", tabindex: "0" }, ...rows);

  const { input, previous, next, count } = tools.find;
  // Lines do not wrap, so a match can sit past the right edge: scroll sideways to where it starts.
  let locate = () => -1;
  const showColumn = (line) => {
    const column = locate(line);
    if (column < 0) {
      code.scrollLeft = 0;
      return;
    }
    const probe = code.appendChild(element("span", { class: "probe" }, "0".repeat(100)));
    const charWidth = probe.getBoundingClientRect().width / 100;
    probe.remove();
    const x = (GUTTER_CHARS + column + (line.slice(0, column).match(/\t/g)?.length ?? 0) * (TAB_CHARS - 1)) * charWidth;
    if (x < code.scrollLeft + GUTTER_CHARS * charWidth || x > code.scrollLeft + code.clientWidth - 8 * charWidth) {
      code.scrollLeft = Math.max(0, x - code.clientWidth / 3);
    }
  };
  const cursor = new Cursor((row, position) => {
    code.querySelector(".current")?.classList.remove("current");
    row.classList.add("current");
    code.scrollTop = row.offsetTop - (code.clientHeight - row.offsetHeight) / 2;
    showColumn(lines[rows.indexOf(row)]);
    count.textContent = `${position + 1} of ${cursor.items.length}`;
  });

  const search = (matches) => {
    code.querySelectorAll(".hit, .current").forEach((row) => row.classList.remove("hit", "current"));
    cursor.reset(rows.filter((_, i) => matches(lines[i])));
    cursor.items.forEach((row) => row.classList.add("hit"));
    count.textContent = cursor.items.length === 0 ? "No match" : `${cursor.items.length} lines`;
    cursor.move(1);
  };

  input.placeholder = "Find in this file";
  input.oninput = () => {
    const text = input.value.toLowerCase();
    locate = (line) => line.toLowerCase().indexOf(text);
    search((line) => text !== "" && line.toLowerCase().includes(text));
    if (text === "") {
      count.textContent = "";
    }
  };
  previous.onclick = () => cursor.move(-1);
  next.onclick = () => cursor.move(1);
  clear(page, code);

  const node = target.get("node") ?? target.get("bdd");
  if (node) {
    const comment = new RegExp(`\\b${target.has("node") ? "EP" : "BDD"} node\\s+${Number(node)}:`);
    input.value = `${target.has("node") ? "EP" : "BDD"} node ${node}`;
    locate = (line) => line.search(comment);
    search((line) => comment.test(line));
    if (cursor.items.length === 0) {
      count.textContent = "This node left no code here";
    }
  }
  return bindFinder(input, cursor);
}
