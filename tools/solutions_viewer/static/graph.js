import { Cursor, afterPaint, bindFinder, clear, element, fetchTextWithProgress, formatBytes, formatCount, getFileUrl, showError } from "./common.js";

const MAX_SCALE = 4;
const MAX_DRAWN_CHARACTERS = 64e6;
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
  const button = (label, tab, target) => (tab in solution.files ? [element("button", { onclick: () => go(tab, target) }, label)] : []);
  if (kind === "ep") {
    const [, ep, bdd] = node.text.match(IDS_IN_LABEL) ?? [];
    return ep ? [...button("Its P4", "p4", `?node=${ep}`), ...button("Its controller code", "controller", `?node=${ep}`), ...button(`BDD node ${bdd}`, "bdd", `?node=${bdd}`)] : [];
  }
  if (kind === "bdd") {
    return [...button("In the plan", "ep", `?q=${encodeURIComponent(`BDDNode=${node.id}]`)}`), ...button("Its P4", "p4", `?bdd=${node.id}`), ...button("Its controller code", "controller", `?bdd=${node.id}`)];
  }
  return [];
}

// The graphs drawn so far, with the dot each was drawn from, the latest last, so that going back to one whose dot is
// the same doesn't draw it again.
const drawn = new Map();
let worker = null;
let drawing = null;

function remember(key, dot, svg) {
  drawn.delete(key);
  drawn.set(key, { dot, svg });
  const size = ({ dot, svg }) => dot.length + svg.length;
  let characters = [...drawn.values()].reduce((sum, graph) => sum + size(graph), 0);
  for (const [oldest, graph] of drawn) {
    if (characters <= MAX_DRAWN_CHARACTERS || oldest === key) {
      break;
    }
    drawn.delete(oldest);
    characters -= size(graph);
  }
}

// One graph is drawn at a time: another stops the one under way, whose page was left.
function drawWithGraphviz(key, dot) {
  if (drawing?.key === key && drawing.dot === dot) {
    return drawing.promise;
  }
  if (drawing) {
    worker.terminate();
    worker = null;
    drawing.reject(new Error("Stopped"));
  }
  worker ??= new Worker(new URL("graphviz-worker.js", import.meta.url), { type: "module" });
  const promise = new Promise((resolve, reject) => {
    drawing = { key, dot, reject };
    worker.onmessage = ({ data }) => {
      drawing = null;
      data.error === undefined ? resolve(data.svg) : reject(new Error(data.error));
    };
    worker.onerror = (event) => {
      drawing = null;
      worker = null;
      reject(new Error(event.message || "Graphviz could not start"));
    };
    worker.postMessage(dot);
  });
  drawing.promise = promise;
  return promise;
}

// A graph's SVG, telling onStep when its dot file is downloading, with the bytes received, and when it is drawing.
// The dot file is always downloaded, so that a graph is drawn again when its file changed.
export async function getSvg(solution, kind, onStep = () => {}) {
  const key = `${solution.name}/${kind}`;
  onStep("download", 0);
  const dot = await fetchTextWithProgress(getFileUrl(solution, kind), (received) => onStep("download", received));
  if (drawn.get(key)?.dot !== dot) {
    onStep("draw");
    remember(key, dot, await drawWithGraphviz(key, dot));
  }
  const { svg } = drawn.get(key);
  remember(key, dot, svg);
  return svg;
}

// The graph fills the page; its legend and size go in the page's head, a chosen node, with the ways on from it, in a
// card over the graph's corner, and finding and moving in the bar over the graph.
export async function openGraph(page, tools, solution, kind, name, target, go) {
  // How far along the graph is: its download counts bytes; Graphviz tells nothing, so its drawing counts seconds;
  // reading and laying out hold up the page, so they show only their names.
  const stage = element("span", {}, `Downloading the ${name}…`);
  const bar = element("progress");
  const detail = element("span", { class: "muted" });
  const notice = element("div", { class: "notice loading", role: "status" }, stage, bar, detail);
  const canvas = element("div", { class: "canvas" }, notice);
  const shown = element("div", { class: "shown", hidden: true });
  const { input, previous, next, count } = tools.find;
  input.placeholder = SEARCH_HINTS[kind];
  clear(page, element("div", { class: "graph" }, canvas, shown));

  const show = (text, value, max) => {
    stage.textContent = text;
    detail.textContent = "";
    if (value === undefined) {
      bar.removeAttribute("value");
    } else {
      Object.assign(bar, { max, value: Math.min(value, max) });
    }
  };
  const size = solution.files[kind];
  let timer;
  let svg;
  try {
    const text = await getSvg(solution, kind, (step, received) => {
      if (step === "download") {
        show(`Downloading the ${name}…`, received, size);
        detail.textContent = `${formatBytes(received)} of ${formatBytes(size)}`;
      } else {
        show(`Drawing the ${name}…`);
        const started = performance.now();
        timer = setInterval(() => (detail.textContent = `${Math.floor((performance.now() - started) / 1000)} s`), 1000);
      }
    });
    clearInterval(timer);
    if (!canvas.isConnected) {
      return () => {};
    }
    show(`Reading the ${name}…`);
    await afterPaint();
    const parsed = new DOMParser().parseFromString(text, "image/svg+xml");
    svg = document.importNode(parsed.documentElement, true);
  } catch (error) {
    clearInterval(timer);
    if (canvas.isConnected) {
      showError(canvas, error.message);
    }
    return () => {};
  }
  if (!canvas.isConnected) {
    return () => {};
  }
  svg.querySelectorAll("script").forEach((script) => script.remove());
  // Laid out hidden under the notice, so that the notice stays up while the page is held up.
  show(`Laying out the ${name}…`);
  await afterPaint();
  if (!canvas.isConnected) {
    return () => {};
  }
  svg.style.visibility = "hidden";
  canvas.append(svg);
  svg.getBBox();
  notice.remove();
  svg.style.visibility = "";

  const graph = new Graph(svg);
  const viewport = new Viewport(canvas, svg);
  const nodes = [...graph.nodes.values()];
  // A graph opens fitted to the page: what it was opened at is marked, not zoomed into.
  let isOpening = true;
  const cursor = new Cursor((node) => select(node, { center: !isOpening }));

  function deselect() {
    svg.querySelectorAll(".selected, .path").forEach((group) => group.classList.remove("selected", "path"));
    shown.hidden = true;
  }

  function select(node, { center = true } = {}) {
    deselect();
    shown.hidden = false;
    const path = graph.getPathFromRoot(node);
    path.forEach((edge) => (edge.group.classList.add("path"), edge.from.group.classList.add("path")));
    node.group.classList.add("selected");
    if (center) {
      viewport.centerOn(node);
    }

    const title = kind === "ss" ? `Plan ${getSummary(node).split(":")[0]}` : `Node ${node.id}`;
    const toNode = (other) => element("button", { title: other.text, onclick: () => select(other) }, getSummary(other).slice(0, 44));
    const links = buildLinks(node, kind, solution, go);
    clear(
      shown,
      element("div", { class: "shown-head" }, element("h3", {}, title), element("button", { class: "close", "aria-label": "Close", onclick: deselect }, "×")),
      element("pre", {}, node.text),
      element("p", { class: "muted small" }, path.length === 0 ? "Root" : `${formatCount(path.length, 0)} steps from the root`),
      ...(links.length > 0 ? [element("div", { class: "node-links" }, ...links)] : []),
      ...(node.parents.length > 0 ? [element("h3", {}, "Comes from"), element("div", { class: "neighbours" }, ...node.parents.map((edge) => toNode(edge.from)))] : []),
      ...(node.children.length > 0 ? [element("h3", {}, "Leads to"), element("div", { class: "neighbours" }, ...node.children.map((edge) => toNode(edge.to)))] : []),
    );

    const position = cursor.items.indexOf(node);
    if (position >= 0) {
      cursor.position = position;
      count.textContent = `${position + 1} of ${cursor.items.length}`;
    }
  }

  function search() {
    const words = input.value.toLowerCase().split(/\s+/).filter(Boolean);
    const found = words.length === 0 ? [] : nodes.filter((node) => words.every((word) => node.searched.includes(word)));
    nodes.forEach((node) => node.group.classList.remove("hit"));
    found.forEach((node) => node.group.classList.add("hit"));
    svg.classList.toggle("searching", found.length > 0);
    cursor.reset(found);
    count.textContent = words.length === 0 ? "" : found.length === 0 ? "No match" : `${found.length} ${found.length === 1 ? "match" : "matches"}`;
  }

  input.addEventListener("input", search);
  previous.onclick = () => cursor.move(-1);
  next.onclick = () => cursor.move(1);
  canvas.addEventListener("click", (event) => {
    const group = event.target.closest?.("g.node");
    if (group) {
      select(graph.nodes.get(group.querySelector("title").textContent), { center: false });
    }
  });
  const solutionNode = nodes.find((node) => node.isChosen && !node.children.some((edge) => edge.to.isChosen));
  const { zoomOut, zoomIn, fit, toSolution } = tools.move;
  zoomOut.onclick = () => viewport.zoom(1 / ZOOM_STEP);
  zoomIn.onclick = () => viewport.zoom(ZOOM_STEP);
  fit.onclick = () => viewport.fit();
  if (solutionNode) {
    toSolution.hidden = false;
    toSolution.onclick = () => select(solutionNode);
  }
  clear(tools.head.size, `${formatCount(nodes.length, 0)} ${kind === "ss" ? "plans" : "nodes"}`);
  clear(tools.head.legend, buildLegend(graph));

  viewport.fit();

  input.value = target.get("q") ?? "";
  search();
  const wanted = graph.nodes.get(target.get("node"));
  if (wanted) {
    select(wanted, { center: false });
  } else if (target.has("q")) {
    cursor.move(1);
  } else if (target.has("node")) {
    count.textContent = `No node ${target.get("node")} here`;
  }
  isOpening = false;
  return bindFinder(input, cursor);
}
