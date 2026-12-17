import { Cursor, bindFinder, clear, element, fetchText } from "./common.js";

const KEYWORDS = new Set(
  ("action apply bit bool case class const control default else enum extern false for header if in inout int key new out package parser register return select size state static " +
    "struct switch table transition true typedef u8 u16 u32 u64 void while actions entries auto namespace using public private include define").split(" "),
);
const TOKENS = /(\/\/.*|\/\*.*?\*\/)|("(?:[^"\\]|\\.)*")|\b([A-Za-z_]\w*)\b/g;
// The comments synapse leaves in the code: the plan's node, and the BDD's, each statement comes from.
const NODE_COMMENT = /\b(EP|BDD) node\s+(\d+)/;
const GRAPH_OF = { EP: "ep", BDD: "bdd" };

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

export async function openCode(page, solution, kind, target, go) {
  clear(page, element("p", { class: "notice" }, "Loading…"));
  const url = `api/solutions/${encodeURIComponent(solution.name)}/file/${kind}`;
  const lines = (await fetchText(url)).replace(/\n$/, "").split("\n");
  const isCode = kind === "p4" || kind === "controller";
  const rows = lines.map((line) => element("div", {}, ...highlightLine(line, isCode, go)));
  const code = element("pre", { class: "code", tabindex: "0" }, ...rows);

  const count = element("span", { class: "count", role: "status" });
  const cursor = new Cursor((row, position) => {
    code.querySelector(".current")?.classList.remove("current");
    row.classList.add("current");
    row.scrollIntoView({ block: "center" });
    count.textContent = `${position + 1} of ${cursor.items.length}`;
  });

  const search = (matches) => {
    code.querySelectorAll(".hit, .current").forEach((row) => row.classList.remove("hit", "current"));
    cursor.reset(rows.filter((_, i) => matches(lines[i])));
    cursor.items.forEach((row) => row.classList.add("hit"));
    count.textContent = cursor.items.length === 0 ? "No match" : `${cursor.items.length} lines`;
    cursor.move(1);
  };

  const input = element("input", {
    type: "search",
    placeholder: "Find in this file",
    "aria-label": "Find in this file",
    oninput: () => {
      const text = input.value.toLowerCase();
      search((line) => text !== "" && line.toLowerCase().includes(text));
      if (text === "") {
        count.textContent = "";
      }
    },
  });
  const finder = element(
    "div",
    { class: "finder" },
    input,
    element("button", { onclick: () => cursor.move(-1), "aria-label": "Previous match" }, "↑"),
    element("button", { onclick: () => cursor.move(1), "aria-label": "Next match" }, "↓"),
    count,
    element("div", { class: "right" }, element("span", { class: "muted" }, `${lines.length} lines`), element("a", { href: url, target: "_blank" }, "Open the raw file")),
  );
  clear(page, finder, code);

  const node = target.get("node") ?? target.get("bdd");
  if (node) {
    const comment = new RegExp(`\\b${target.has("node") ? "EP" : "BDD"} node\\s+${Number(node)}:`);
    input.value = `${target.has("node") ? "EP" : "BDD"} node ${node}`;
    search((line) => comment.test(line));
    if (cursor.items.length === 0) {
      count.textContent = "This node left no code here";
    }
  }
  return bindFinder(input, cursor);
}
