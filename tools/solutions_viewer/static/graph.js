import { Cursor, bindFinder, clear, element, fetchText, formatCount, showError } from "./common.js";

const MAX_LISTED_RESULTS = 200;
const MAX_SCALE = 4;
const READABLE_SCALE = 0.75;
const ZOOM_STEP = 1.3;
const SELECTED_SCALE = 0.9;

// The colours synapse draws an execution plan with.
const PLAN_TARGETS = [
  ["cornflowerblue", "Switch"],
  ["#6495ed", "Switch"],
  ["lightcoral", "Controller"],
  ["#f08080", "Controller"],
  ["orange", "x86"],
  ["#ffa500", "x86"],
];

// The search space draws the plans that led to the solution with this border.
const CHOSEN = ["#7fff00", "chartreuse", "chartreuse1"].flatMap((colour) => [`[fill="${colour}"]`, `[stroke="${colour}"]`]).join(", ");

const SEARCH_HINTS = {
  ep: "Find nodes, e.g. VectorRegister or BDDNode=12",
  bdd: "Find nodes, e.g. map_get or packet_chunks",
  ss: "Find plans, e.g. Module: Recirculate or EP: 545",
};

const IDS_IN_LABEL = /\[EPNode=(\d+),BDDNode=(\d+)\]/;

// Also without spaces, so that HHTable finds "HH Table Read".
function getSearchedText(lines) {
  const text = lines.join(" ").toLowerCase();
  return `${text}\n${text.replaceAll(" ", "")}`;
}

// The search space's labels are tables: each name, in bold, is a text of its own before its value.
function joinNamesToValues(lines) {
  return lines.reduce((joined, line) => {
    const last = joined.at(-1);
    return last?.endsWith(":") && !line.endsWith(":") ? [...joined.slice(0, -1), `${last} ${line}`] : [...joined, line];
  }, []);
}

class Graph {
  constructor(svg) {
    this.nodes = new Map();
    this.edges = [];
    for (const group of svg.querySelectorAll("g.node")) {
      const id = group.querySelector("title").textContent;
      const lines = joinNamesToValues([...group.querySelectorAll("text")].map((text) => text.textContent.trim()).filter(Boolean));
      const shape = group.querySelector("polygon, ellipse");
      this.nodes.set(id, { id, group, lines, text: lines.join("\n"), searched: getSearchedText(lines), fill: shape?.getAttribute("fill") ?? "", isChosen: group.querySelector(CHOSEN) !== null, parents: [], children: [] });
    }
    for (const group of svg.querySelectorAll("g.edge")) {
      const [from, to] = group.querySelector("title").textContent.split("->").map((id) => this.nodes.get(id));
      if (from && to) {
        const edge = { from, to, group };
        this.edges.push(edge);
        from.children.push(edge);
        to.parents.push(edge);
      }
    }
  }

  getPathFromRoot(node) {
    const path = [];
    const seen = new Set([node]);
    for (let edge = node.parents[0]; edge && !seen.has(edge.from); edge = edge.from.parents[0]) {
      seen.add(edge.from);
      path.push(edge);
    }
    return path;
  }
}

class Viewport {
  constructor(canvas, svg) {
    this.canvas = canvas;
    this.svg = svg;
    const [, , width, height] = svg.getAttribute("viewBox").split(/[\s,]+/).map(Number);
    Object.assign(this, { width, height, x: 0, y: 0, scale: 1 });
    svg.setAttribute("width", width);
    svg.setAttribute("height", height);
    this.bind();
  }

  apply() {
    this.svg.style.transform = `translate(${this.x}px, ${this.y}px) scale(${this.scale})`;
  }

  getFitScale() {
    return Math.min(this.canvas.clientWidth / this.width, this.canvas.clientHeight / this.height) * 0.97;
  }

  fit() {
    this.scale = Math.min(1, this.getFitScale());
    this.x = (this.canvas.clientWidth - this.width * this.scale) / 2;
    this.y = (this.canvas.clientHeight - this.height * this.scale) / 2;
    this.apply();
  }

  zoom(factor, x = this.canvas.clientWidth / 2, y = this.canvas.clientHeight / 2) {
    const scale = Math.max(Math.min(this.getFitScale() / 2, 1), Math.min(MAX_SCALE, this.scale * factor));
    this.x = x - ((x - this.x) * scale) / this.scale;
    this.y = y - ((y - this.y) * scale) / this.scale;
    this.scale = scale;
    this.apply();
  }

  // `top` puts the node near the top instead of in the middle, for a root.
  centerOn(node, scale = Math.max(this.scale, SELECTED_SCALE), top = false) {
    const box = node.group.getBoundingClientRect();
    const canvas = this.canvas.getBoundingClientRect();
    const x = (box.left + box.width / 2 - canvas.left - this.x) / this.scale;
    const y = (box.top + box.height / 2 - canvas.top - this.y) / this.scale;
    this.scale = scale;
    this.x = canvas.width / 2 - x * scale;
    this.y = (top ? 40 + (box.height / 2 / this.scale) * scale : canvas.height / 2) - y * scale;
    this.apply();
  }

  bind() {
    const pointers = new Map();
    let moved = false;
    const at = (event) => {
      const canvas = this.canvas.getBoundingClientRect();
      return { x: event.clientX - canvas.left, y: event.clientY - canvas.top };
    };
    this.canvas.addEventListener(
      "wheel",
      (event) => {
        event.preventDefault();
        const { x, y } = at(event);
        this.zoom(Math.exp(-event.deltaY * (event.deltaMode === 1 ? 0.05 : 0.0016)), x, y);
      },
      { passive: false },
    );
    this.canvas.addEventListener("pointerdown", (event) => {
      pointers.set(event.pointerId, at(event));
      moved = false;
    });
    this.canvas.addEventListener("pointermove", (event) => {
      const before = pointers.get(event.pointerId);
      if (!before) {
        return;
      }
      const now = at(event);
      if (!moved && Math.hypot(now.x - before.x, now.y - before.y) < 4) {
        return;
      }
      if (!moved) {
        moved = true;
        this.canvas.setPointerCapture(event.pointerId);
        this.canvas.classList.add("dragging");
      }
      if (pointers.size === 2) {
        const [other] = [...pointers].filter(([id]) => id !== event.pointerId).map(([, position]) => position);
        const distance = (p) => Math.hypot(p.x - other.x, p.y - other.y);
        this.zoom(distance(now) / Math.max(1, distance(before)), other.x, other.y);
      } else {
        this.x += now.x - before.x;
        this.y += now.y - before.y;
        this.apply();
      }
      pointers.set(event.pointerId, now);
    });
    const release = (event) => {
      pointers.delete(event.pointerId);
      this.canvas.classList.remove("dragging");
    };
    this.canvas.addEventListener("pointerup", release);
    this.canvas.addEventListener("pointercancel", release);
    // A drag that ends over a node is not a click on it.
    this.canvas.addEventListener("click", (event) => moved && event.stopPropagation(), { capture: true });
  }
}

function getSummary(node) {
  const [first = node.id, ...rest] = node.lines;
  if (first.startsWith("EP: ")) {
    return `${first.slice(4)}: ${rest.find((line) => line.startsWith("Module: "))?.slice(8) ?? ""}`;
  }
  return IDS_IN_LABEL.test(first) ? `${first.match(IDS_IN_LABEL)[1]}: ${rest.join(" ")}` : node.lines.join(" ");
}

function buildLegend(graph) {
  const present = new Set([...graph.nodes.values()].map((node) => node.fill));
  const targets = PLAN_TARGETS.filter(([colour]) => present.has(colour));
  const entries = targets.map(([colour, name]) => [`background: ${colour}`, name]);
  if ([...graph.nodes.values()].some((node) => node.isChosen)) {
    entries.push(["border: 3px solid #7fff00", "On the way to the solution"]);
  }
  return element("div", { class: "legend" }, ...entries.map(([style, name]) => element("span", {}, element("i", { style }), name)));
}

function buildLinks(node, kind, solution, go) {
  const button = (label, tab, target) => (solution.files.includes(tab) ? [element("button", { onclick: () => go(tab, target) }, label)] : []);
  if (kind === "ep") {
    const [, ep, bdd] = node.text.match(IDS_IN_LABEL) ?? [];
    return ep ? [...button("Its P4", "p4", `?node=${ep}`), ...button("Its controller code", "controller", `?node=${ep}`), ...button(`BDD node ${bdd}`, "bdd", `?node=${bdd}`)] : [];
  }
  if (kind === "bdd") {
    return [...button("In the plan", "ep", `?q=${encodeURIComponent(`BDDNode=${node.id}]`)}`), ...button("Its P4", "p4", `?bdd=${node.id}`), ...button("Its controller code", "controller", `?bdd=${node.id}`)];
  }
  return [];
}

export async function openGraph(page, solution, kind, name, target, go) {
  const canvas = element("div", { class: "canvas" }, element("p", { class: "notice" }, `Drawing the ${name}…`));
  const results = element("section");
  const details = element("section");
  const side = element("aside", { class: "side", "aria-label": "Nodes" }, details, results);
  const count = element("span", { class: "count", role: "status" });
  const input = element("input", { type: "search", placeholder: SEARCH_HINTS[kind], "aria-label": "Find nodes", disabled: true });
  const right = element("div", { class: "right" });
  const previous = element("button", { "aria-label": "Previous match" }, "↑");
  const next = element("button", { "aria-label": "Next match" }, "↓");
  clear(page, element("div", { class: "finder" }, input, previous, next, count, right), element("div", { class: "graph" }, canvas, side));

  const url = `api/solutions/${encodeURIComponent(solution.name)}`;
  let svg;
  try {
    const parsed = new DOMParser().parseFromString(await fetchText(`${url}/graph/${kind}`), "image/svg+xml");
    svg = document.importNode(parsed.documentElement, true);
  } catch (error) {
    showError(canvas, error.message);
    return () => {};
  }
  if (!canvas.isConnected) {
    return () => {};
  }
  svg.querySelectorAll("script").forEach((script) => script.remove());
  clear(canvas, svg);

  const graph = new Graph(svg);
  const viewport = new Viewport(canvas, svg);
  const nodes = [...graph.nodes.values()];
  const cursor = new Cursor((node) => select(node));

  function select(node, { center = true } = {}) {
    svg.querySelectorAll(".selected, .path").forEach((group) => group.classList.remove("selected", "path"));
    const path = graph.getPathFromRoot(node);
    path.forEach((edge) => (edge.group.classList.add("path"), edge.from.group.classList.add("path")));
    node.group.classList.add("selected");
    if (center) {
      viewport.centerOn(node);
    }

    const toNode = (other) => element("button", { title: other.text, onclick: () => select(other) }, getSummary(other).slice(0, 44));
    clear(
      details,
      element("h3", {}, kind === "ss" ? `Plan ${getSummary(node).split(":")[0]}` : `Node ${node.id}`),
      element("pre", {}, node.text),
      element("div", { class: "buttons" }, ...buildLinks(node, kind, solution, go)),
      ...(node.parents.length > 0 ? [element("h3", {}, "Comes from"), element("div", { class: "results" }, ...node.parents.map((edge) => toNode(edge.from)))] : []),
      ...(node.children.length > 0 ? [element("h3", {}, "Leads to"), element("div", { class: "results" }, ...node.children.map((edge) => toNode(edge.to)))] : []),
      element("p", { class: "muted" }, path.length === 0 ? "This is the root." : `${formatCount(path.length, 0)} steps from the root, in orange.`),
    );

    const position = cursor.items.indexOf(node);
    if (position >= 0) {
      cursor.position = position;
      count.textContent = `${position + 1} of ${cursor.items.length}`;
    }
    results.querySelectorAll("button").forEach((button, i) => button.setAttribute("aria-current", String(i === position)));
    results.querySelectorAll("button")[position]?.scrollIntoView({ block: "nearest" });
  }

  function search() {
    const words = input.value.toLowerCase().split(/\s+/).filter(Boolean);
    const found = words.length === 0 ? [] : nodes.filter((node) => words.every((word) => node.searched.includes(word)));
    nodes.forEach((node) => node.group.classList.remove("hit"));
    found.forEach((node) => node.group.classList.add("hit"));
    svg.classList.toggle("searching", found.length > 0);
    cursor.reset(found);
    count.textContent = words.length === 0 ? "" : found.length === 0 ? "No match" : `${found.length} ${found.length === 1 ? "match" : "matches"}`;
    if (words.length === 0) {
      clear(
        results,
        buildLegend(graph),
        element("p", { class: "muted" }, "Drag to move, scroll to zoom, click a node for its details. ", element("kbd", {}, "/"), " searches, ", element("kbd", {}, "Enter"), " and ", element("kbd", {}, "Shift+Enter"), " step through the matches."),
      );
      return;
    }
    const listed = found.slice(0, MAX_LISTED_RESULTS);
    clear(
      results,
      element("h3", {}, found.length === 0 ? "No node matches" : `${found.length} matching ${found.length === 1 ? "node" : "nodes"}`),
      element("div", { class: "results" }, ...listed.map((node, i) => element("button", { title: node.text, onclick: () => cursor.moveTo(i) }, getSummary(node)))),
      ...(found.length > listed.length ? [element("p", { class: "muted" }, `Only the first ${MAX_LISTED_RESULTS} are listed. The arrows reach them all.`)] : []),
    );
  }

  input.disabled = false;
  input.addEventListener("input", search);
  previous.addEventListener("click", () => cursor.move(-1));
  next.addEventListener("click", () => cursor.move(1));
  canvas.addEventListener("click", (event) => {
    const group = event.target.closest?.("g.node");
    if (group) {
      select(graph.nodes.get(group.querySelector("title").textContent), { center: false });
    }
  });
  const solutionNode = nodes.find((node) => node.isChosen && !node.children.some((edge) => edge.to.isChosen));
  clear(
    right,
    element("span", { class: "muted" }, `${formatCount(nodes.length, 0)} ${kind === "ss" ? "plans" : "nodes"}`),
    ...(solutionNode ? [element("button", { onclick: () => select(solutionNode) }, "Go to the solution")] : []),
    element("button", { onclick: () => viewport.zoom(1 / ZOOM_STEP), "aria-label": "Zoom out" }, "−"),
    element("button", { onclick: () => viewport.zoom(ZOOM_STEP), "aria-label": "Zoom in" }, "+"),
    element("button", { onclick: () => viewport.fit() }, "Fit"),
    element("a", { href: `${url}/graph/${kind}`, download: `${solution.name}-${kind}.svg` }, "SVG"),
    element("a", { href: `${url}/file/${kind}`, target: "_blank" }, "dot"),
  );

  viewport.fit();
  const root = nodes.find((node) => node.parents.length === 0);
  if (viewport.scale < READABLE_SCALE && root) {
    viewport.centerOn(root, READABLE_SCALE, true);
  }

  input.value = target.get("q") ?? "";
  search();
  const wanted = graph.nodes.get(target.get("node"));
  if (wanted) {
    select(wanted);
  } else if (target.has("q")) {
    cursor.move(1);
  } else if (target.has("node")) {
    count.textContent = `No node ${target.get("node")} here`;
  }
  return bindFinder(input, cursor);
}
