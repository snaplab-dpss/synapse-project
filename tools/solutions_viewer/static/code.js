import { Cursor, bindFinder, clear, element, fetchText } from "./common.js";

const KEYWORDS = new Set(
  ("action apply bit bool case class const control default else enum extern false for header if in inout int key new out package parser register return select size state static " +
    "struct switch table transition true typedef u8 u16 u32 u64 void while actions entries auto namespace using public private include define").split(" "),
);
const TOKENS = /(\/\/.*|\/\*.*?\*\/)|("(?:[^"\\]|\\.)*")|\b([A-Za-z_]\w*)\b/g;
// The comments synapse leaves in the code: the plan's node, and the BDD's, each statement comes from.
const NODE_COMMENT = /\b(EP|BDD) node\s+(\d+)/;
const GRAPH_OF = { EP: "ep", BDD: "bdd" };
// Must match the line-number gutter (padding-left) and tab-size of .code in style.css.
const GUTTER_CHARS = 7;
const TAB_CHARS = 2;

function highlightLine(text, isCode, go) {
  if (!isCode) {
    return [text];
  }
  const parts = [];
  let end = 0;
  for (const match of text.matchAll(TOKENS)) {
    const [token, comment, string, word] = match;
    const style = comment ? "c" : string ? "s" : KEYWORDS.has(word) ? "k" : null;
    if (style === null) {
      continue;
    }
    parts.push(text.slice(end, match.index));
    const node = comment?.match(NODE_COMMENT);
    const link = node && element("a", { href: "#", title: `Show in the ${node[1] === "EP" ? "execution plan" : "BDD"}`, onclick: (event) => (event.preventDefault(), go(GRAPH_OF[node[1]], `?node=${node[2]}`)) }, token);
    parts.push(element("span", { class: style }, link ?? token));
    end = match.index + token.length;
  }
  parts.push(text.slice(end));
  return parts;
}

// The code fills the page, under the bar that finds in it.
export async function openCode(page, tools, solution, kind, target, go) {
  clear(page, element("p", { class: "notice" }, "Loading…"));
  const url = `api/solutions/${encodeURIComponent(solution.name)}/file/${kind}`;
  const lines = (await fetchText(url)).replace(/\n$/, "").split("\n");
  const isCode = kind === "p4" || kind === "controller";
  const rows = lines.map((line) => element("div", {}, ...highlightLine(line, isCode, go)));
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
