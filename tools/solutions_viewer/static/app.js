import { openGraph } from "./graph.js";
import { openCode } from "./code.js";
import { openReport } from "./report.js";
import { STATISTICS_SECTIONS, buildStatistics } from "./stats.js";
import { facts, field, group, options, viewList } from "./board.js";
import { clear, element, fetchJson, formatChurn, formatCount, formatPercent, formatRate, showError } from "./common.js";

const board = document.getElementById("board");
const page = document.getElementById("page");

const formatMpps = (pps) => (pps > 0 && pps < 5e4 ? "<0.1" : formatCount(pps / 1e6, pps < 1e7 ? 1 : 0));
// The testbed tries no rate below 1 Mpps: a measurement under it only says that the solution is slower.
const SLOWEST_TRIED_PPS = 1e6;
const formatMeasuredMpps = (pps) => (pps < SLOWEST_TRIED_PPS ? "<1" : formatMpps(pps));
const formatMeasuredRate = (pps) => (pps < SLOWEST_TRIED_PPS ? "<1 Mpps" : formatRate(pps));
const formatPercentPoints = (value) => formatCount(100 * value, 1); // in a cell, where the scale has the unit
const formatSeconds = (seconds) => formatCount(seconds, 0);

// What the overview can show. Both kinds of performance share a colour scale, so that they compare.
const MODES = {
  measured: {
    label: "Measured performance",
    section: "Performance",
    short: "Measured",
    metrics: { measured: { label: "Throughput", value: (e) => e.measured?.pps ?? null, format: formatMpps, formatCell: formatMeasuredMpps } },
  },
  predicted: {
    label: "Predicted performance",
    section: "Performance",
    short: "Predicted",
    metrics: { predicted: { label: "Throughput", value: (e) => e.tput_pps, format: formatMpps } },
  },
  resources: {
    label: "Resource utilization",
    choice: "Resource",
    metrics: {
      stages: { label: "Pipeline stages", value: (e) => e.stages, format: formatPercent, formatCell: formatPercentPoints, max: 1 },
      sram: { label: "SRAM", value: (e) => e.sram, format: formatPercent, formatCell: formatPercentPoints },
      vliw: { label: "VLIW", value: (e) => e.vliw, format: formatPercent, formatCell: formatPercentPoints },
      all: { label: "Mean of all resources", value: (e) => e.all_resources, format: formatPercent, formatCell: formatPercentPoints },
    },
  },
  design: {
    label: "Design",
    choice: "Aspect",
    metrics: {
      datastructures: {
        label: "Data structures",
        category: (e) => e.data_structures.join(", "),
      },
      program: {
        label: "P4 program",
        category: (e) => e.program,
        name: getProgramLetter,
      },
      recirculations: { label: "Recirculations", value: (e) => e.recirculations, format: String },
    },
  },
  search: {
    label: "Search",
    choice: "Measure",
    metrics: {
      time: { label: "Time", value: (e) => e.search_seconds, format: formatSeconds },
      steps: { label: "Steps", value: (e) => e.search_steps, format: String },
      backtracks: { label: "Backtracks", value: (e) => e.backtracks, format: String },
    },
  },
  statistics: {
    label: "Statistics",
    choice: "Topic",
    metrics: STATISTICS_SECTIONS,
  },
};
const CATEGORY_COLORS = 8; // beyond the palette's distinguishable colours, a category is grey, and its label tells it apart
const COLOR_STEPS = 7;
const SCALE_UNITS = { measured: " Mpps", predicted: " Mpps", time: " s" };

const TABS = [
  ["overview", "Overview"],
  ["ep", "Execution plan"],
  ["bdd", "BDD"],
  ["ss", "Search space"],
  ["p4", "P4"],
  ["controller", "Controller"],
  ["report", "Report"],
];
const NAME = "Tessera Explorer";
// The same on every page, always leading home.
const buildHome = () => element("header", {}, element("a", { href: "#/", class: "home" }, element("h1", {}, NAME)));
const GRAPHS = { ep: "execution plan", bdd: "BDD", ss: "search space" };

const EXPERT = "Expert";
const FACETS = [
  ["nf", "NF", (s) => s.nf, (s) => s.nf_label],
  ["system", "System", (s) => (s.is_expert ? EXPERT : s.system), (s) => (s.is_expert ? EXPERT : s.system)],
  ["churn", "Churn (flows per minute)", (s) => s.churn_fpm, (s) => formatChurn(s.churn_fpm)],
  ["skew", "Skew", (s) => s.skew, (s) => String(s.skew)],
];

let solutions = [];
// Gallium finds one solution whatever the workload: the testbed runs "gallium-<nf>", and each "gallium-<workload>" only
// carries the throughput Synapse predicts for it under that workload. These are the solutions without those.
let deployed = [];
const isGalliumPrediction = (s) => s.system === "Gallium" && s.churn_fpm !== null;
let unreadable = {};
let entries = { statistics: [], measured: [], predicted: [], resources: [], design: [], search: [] }; // by mode: what its cells stand for
let notes = {};
let programs = new Map(); // NF -> program -> letter
let closeTab = () => {};

// ---- Filters, kept in the URL so that a view can be shared

// The statistics come last: the heatmaps are what one opens the page for.
function getModes() {
  return Object.keys(MODES).filter((mode) => entries[mode].length > 0);
}

function readFilters(query) {
  const params = new URLSearchParams(query);
  const filters = { q: params.get("q") ?? "", mode: params.get("mode"), metric: params.get("metric"), ds: params.get("ds") ?? "" };
  for (const [key] of FACETS) {
    filters[key] = new Set((params.get(key) ?? "").split(",").filter(Boolean));
  }
  if (!getModes().includes(filters.mode)) {
    filters.mode = getModes()[0];
  }
  if (!MODES[filters.mode].metrics[filters.metric]) {
    filters.metric = Object.keys(MODES[filters.mode].metrics)[0];
  }
  return filters;
}

function writeFilters(filters) {
  const params = new URLSearchParams();
  for (const [key, value] of Object.entries(filters)) {
    const text = value instanceof Set ? [...value].join(",") : value;
    const isDefault = text === "" || (key === "mode" && text === getModes()[0]) || (key === "metric" && text === Object.keys(MODES[filters.mode].metrics)[0]);
    if (!isDefault) {
      params.set(key, text);
    }
  }
  const query = params.toString();
  return query ? `#/?${query}` : "#/";
}

// `churn:1M` or `ds:HHTable` names a property; any other word may be anywhere in the solution's name or properties.
function describeForSearch(solution) {
  const properties = [`nf:${solution.nf}`, `nf:${solution.nf_label}`, `system:${solution.system}`, ...(solution.is_expert ? ["system:expert"] : []), ...solution.data_structures.map((ds) => `ds:${ds}`)];
  if (solution.churn_fpm !== null) {
    properties.push(`churn:${solution.churn_fpm}`, `churn:${formatChurn(solution.churn_fpm)}`, `skew:${solution.skew}`, `s=${solution.skew}`);
  }
  return properties.map((property) => property.toLowerCase());
}

function matchesQuery(solution, query) {
  const properties = describeForSearch(solution);
  const text = [solution.name, solution.nf_name, ...properties].join(" ").toLowerCase();
  return query.toLowerCase().split(/\s+/).filter(Boolean).every((word) => (/[:=]/.test(word) ? properties.includes(word) : text.includes(word)));
}

function matches(solution, filters) {
  return (
    FACETS.every(([key, , value]) => filters[key].size === 0 || filters[key].has(String(value(solution)))) &&
    (filters.ds === "" || solution.data_structures.includes(filters.ds)) &&
    matchesQuery(solution, filters.q)
  );
}

// ---- Overview

function describeWorkload(solution) {
  return solution.churn_fpm === null ? "every workload" : `churn ${formatChurn(solution.churn_fpm)} fpm, skew ${solution.skew}`;
}

// A solution for every workload was still predicted with the profile of one.
function describePrediction(solution) {
  const [, churn, skew] = solution.profile.match(/-c(\d+)-(?:unif|zipf([\d_]+))/) ?? [];
  return churn ? `predicted for ${formatChurn(Number(churn))} fpm, skew ${(skew ?? "0").replace("_", ".")}` : `predicted with ${solution.profile}`;
}

function getProgramLetter(solution) {
  return programs.get(solution.nf)?.get(solution.program) ?? "";
}

function linkTo(solution, tab = "overview", target = "") {
  return `#/solution/${encodeURIComponent(solution.name)}/${tab}${target}`;
}

function getCellLook(solution, { metric, max, categories }) {
  if (metric.category) {
    const position = categories.get(metric.category(solution));
    return [position < CATEGORY_COLORS ? `c${position}` : "c-other", metric.name ? metric.name(solution) : String(position + 1)];
  }
  const value = metric.value(solution);
  const step = value === null ? "" : `b${Math.min(COLOR_STEPS - 1, Math.floor((value / Math.max(max, 1e-9)) * COLOR_STEPS))}`;
  return [step, value === null ? "–" : (metric.formatCell ?? metric.format)(value)];
}

// look: { focused, opens }; a cell opens its solution, if it has a page and look.opens.
function buildCell(solution, scale, look, single = false) {
  const [colour, text] = getCellLook(solution, scale);
  const label = `${solution.nf_label}, ${solution.system}, ${describeWorkload(solution)}: ${scale.metric.label} ${text}`;
  const className = `cell ${colour}${single ? " single" : ""}`;
  const content = element("span", {}, text);
  if (!look.opens || !solution.name) {
    return element("span", { class: className, "aria-label": label }, content);
  }
  return element("a", { class: className, href: linkTo(solution), "aria-label": `${label}: open` }, content);
}

function buildHeatmap(shown, all, scale, look) {
  const churns = [...new Set(all.map((s) => s.churn_fpm))].sort((a, b) => b - a);
  const skews = [...new Set(all.map((s) => s.skew))].sort((a, b) => a - b);
  const at = new Map(shown.map((s) => [`${s.churn_fpm} ${s.skew}`, s]));
  const cellAt = (churn, skew) => {
    const solution = at.get(`${churn} ${skew}`);
    return element("td", {}, solution ? buildCell(solution, scale, look) : element("span", { class: "cell empty" }));
  };
  const rows = churns.map((churn, i) =>
    element(
      "tr",
      {},
      ...(i === 0 ? [element("th", { class: "axis", rowspan: churns.length }, element("span", {}, "Churn (fpm)"))] : []),
      element("th", { scope: "row" }, formatChurn(churn)),
      ...skews.map((skew) => cellAt(churn, skew)),
    ),
  );
  return element(
    "table",
    { class: "heatmap" },
    element("colgroup", {}, element("col", { class: "axis" }), element("col", { class: "ticks" }), element("col", { span: skews.length })),
    element("tbody", {}, ...rows),
    element(
      "tfoot",
      {},
      element("tr", {}, element("td", { colspan: 2 }), ...skews.map((skew) => element("th", { scope: "col" }, String(skew)))),
      element("tr", {}, element("td", { colspan: 2 }), element("th", { colspan: skews.length }, "Skew")),
    ),
  );
}

function buildSystem(system, shown, all, mode, scale, look, label = system) {
  const workloadAgnostic = shown.filter((s) => s.churn_fpm === null);
  const groups = Map.groupBy(
    shown.filter((s) => s.churn_fpm !== null),
    (s) => `${s.flows} ${s.heuristic}`,
  );
  const count = new Set(shown.map((s) => s.program)).size;
  const isAgnostic = workloadAgnostic.length === shown.length;
  const isForOneWorkload = mode === "predicted" && isAgnostic && shown.length === 1;
  const note = isForOneWorkload ? describePrediction(shown[0]) : shown[0].is_expert ? "expert solution" : system === "Gallium" ? (mode === "predicted" && !isAgnostic ? "one solution, predicted under each workload" : "one solution for every workload") : isAgnostic ? "one solution for every workload" : `${shown.length} workloads, ${count} ${count === 1 ? "program" : "programs"}`;
  return element(
    "div",
    // Each system keeps one colour, the one the statistics' charts give it.
    { class: `system by-${shown[0].is_expert ? "expert" : system.toLowerCase()}` },
    element("h3", {}, element("span", { class: "system-name" }, label), ...(look.focused ? [element("span", {}, note)] : [])),
    ...workloadAgnostic.map((s) => element("div", { class: "single-map" }, buildCell(s, scale, look, true), element("span", { class: "caption" }, mode === "predicted" ? describePrediction(s) : "every workload"))),
    ...[...groups.values()].flatMap((group) => {
      const { flows, heuristic } = group[0];
      const title = groups.size > 1 ? [element("div", { class: "muted small" }, `${formatCount(flows, 0)} flows, ${heuristic}`)] : [];
      return [...title, buildHeatmap(group, all.filter((s) => s.flows === flows && s.heuristic === heuristic && s.system === system), scale, look)];
    }),
  );
}

function buildCategoryLegend(categories, metric) {
  if (!metric.category || metric.name) {
    return [];
  }
  const items = [...categories].map(([category, position]) => element("li", {}, element("span", { class: position < CATEGORY_COLORS ? `cell c${position}` : "cell c-other" }, String(position + 1)), category || "none"));
  return [element("ul", { class: "categories" }, ...items)];
}

// Each NF numbers its categories in order of appearance, so that colours stay put when filters change.
function getCategories(metric, all) {
  const categories = new Map();
  for (const entry of all) {
    const category = metric.category(entry);
    if (!categories.has(category)) {
      categories.set(category, categories.size);
    }
  }
  return categories;
}

const COLUMNS = ["Gallium", "Tessera", EXPERT];
const columnOf = (s) => (s.is_expert ? EXPERT : s.system);

function getNfScale(ofNf, mode, metricScale) {
  const all = entries[mode].filter((s) => s.nf === ofNf[0].nf);
  return [all, { ...metricScale, categories: metricScale.metric.category ? getCategories(metricScale.metric, all) : null }];
}

// One NF: its systems side by side, with values and axes.
function buildFocus(ofNf, mode, metricScale, look) {
  const [all, scale] = getNfScale(ofNf, mode, metricScale);
  const name = ofNf[0].nf_name === ofNf[0].nf_label ? "" : ofNf[0].nf_name;
  return element(
    "section",
    { class: "card focus" },
    element("header", {}, element("h2", {}, ofNf[0].nf_label), element("span", { class: "muted" }, name)),
    element("div", { class: "systems" }, ...[...Map.groupBy(ofNf, (s) => s.system)].map(([system, ofSystem]) => buildSystem(system, ofSystem, all, mode, scale, look))),
    ...(scale.categories ? buildCategoryLegend(scale.categories, metricScale.metric) : []),
    ...(mode === "measured" && notes[ofNf[0].nf] ? [element("p", { class: "muted small" }, notes[ofNf[0].nf])] : []),
  );
}

// Many NFs: a section each, its maps one under the other, Gallium's then Tessera's then the experts'.
function buildMatrix(shown, mode, metricScale, look) {
  const rows = [...Map.groupBy(shown, (s) => s.nf).values()].map((ofNf) => {
    const [all, scale] = getNfScale(ofNf, mode, metricScale);
    const bySystem = Map.groupBy(ofNf, (s) => s.system);
    const maps = [
      ...COLUMNS.slice(0, 2).filter((system) => bySystem.has(system)).map((system) => buildSystem(system, bySystem.get(system), all, mode, scale, look)),
      ...[...bySystem].filter(([, ofSystem]) => ofSystem[0].is_expert).map(([system, ofSystem]) => buildSystem(system, ofSystem, all, mode, scale, look, `${system} (expert)`)),
    ];
    const name = ofNf[0].nf_name === ofNf[0].nf_label ? "" : ofNf[0].nf_name;
    return element("section", { class: "nf-row" }, element("header", {}, element("h2", {}, ofNf[0].nf_label), element("span", { class: "muted" }, name)), element("div", { class: "maps" }, ...maps));
  });
  return element("div", { class: "matrix" }, ...rows);
}

function buildGrid(shown, mode, metricScale, look) {
  return look.focused ? buildFocus(shown, mode, metricScale, look) : buildMatrix(shown, mode, metricScale, look);
}

function getScale(filters) {
  const metric = MODES[filters.mode].metrics[filters.metric];
  if (metric.category || filters.mode === "statistics") {
    return { metric, max: 0 };
  }
  const isThroughput = filters.mode === "measured" || filters.mode === "predicted";
  const values = isThroughput ? [...entries.measured.map((e) => e.measured.pps), ...entries.predicted.map((e) => e.tput_pps)] : entries[filters.mode].map(metric.value);
  return { metric, max: metric.max ?? Math.max(0, ...values.filter((v) => v !== null)) };
}

// The board's views, every one always listed: each heading holds the plots of one kind.
function getViewSections() {
  const sections = new Map();
  for (const mode of getModes()) {
    const { label, section = label, short, metrics } = MODES[mode];
    const leaves = Object.entries(metrics).map(([metric, { label: metricLabel }]) => ({ mode, metric, label: Object.keys(metrics).length > 1 ? metricLabel : (short ?? metricLabel) }));
    sections.set(section, [...(sections.get(section) ?? []), ...leaves]);
  }
  return sections;
}

function showOverview(query) {
  const filters = readFilters(query);
  document.title = NAME;

  const set = (change) => {
    Object.assign(filters, change);
    redraw();
  };
  const toggle = (key, value) => {
    filters[key].has(value) ? filters[key].delete(value) : filters[key].add(value);
    redraw();
  };
  const open = (entry) => entry.name && (location.hash = linkTo(entry));

  // The board never changes but for what is pressed: every view and every filter value is always there.
  const search = element("input", { type: "search", value: filters.q, placeholder: "Search, e.g. kvs churn:1M", "aria-label": "Search solutions", title: "Any word, or a property: nf:, system:, churn:, skew:, ds:", oninput: () => set({ q: search.value }) });
  // The views as a tree: a folder for each kind of plot, the plots in it.
  const views = [...getViewSections()].map(([section, leaves]) => ({ section, leaves, body: element("ul", {}) }));
  const filterRows = new Map([...FACETS.map(([key, label]) => [key, label]), ["ds", "Data structure"]].map(([key, label]) => [key, { label, body: element("div", { class: `pills by-${key}` }) }]));
  const reset = element("button", { class: "link", onclick: () => (location.hash = writeFilters({ mode: filters.mode, metric: filters.metric })) }, "Clear all");
  clear(
    board,
    buildHome(),
    group("View", element("ul", { class: "tree" }, ...views.map(({ section, body }) => element("li", {}, element("span", { class: "folder" }, section), body)))),
    element("section", { class: "group" }, element("div", { class: "group-head" }, element("h2", {}, "Filters"), reset), search, ...[...filterRows.values()].map(({ label, body }) => field(label, body))),
  );
  const offered = [...solutions, ...entries.measured];

  function drawViews() {
    for (const { leaves, body } of views) {
      clear(body, ...leaves.map(({ mode, metric, label }) => element("li", {}, element("button", { class: "leaf", "aria-pressed": String(mode === filters.mode && metric === filters.metric), onclick: () => set({ mode, metric }) }, label))));
    }
  }

  function drawFilters() {
    for (const [key, , value, name] of FACETS) {
      const choices = new Map(offered.filter((s) => value(s) !== null).map((s) => [String(value(s)), name(s)]));
      const ordered = key === "churn" || key === "skew" ? [...choices].sort((a, b) => a[0] - b[0]) : [...choices];
      clear(filterRows.get(key).body, ...options(ordered.map(([option, text]) => ({ label: text, pressed: filters[key].has(option), onclick: () => toggle(key, option) }))).children);
    }
    const dataStructures = [...new Set(solutions.flatMap((s) => s.data_structures))].sort();
    clear(filterRows.get("ds").body, ...options(dataStructures.map((name) => ({ label: name, pressed: filters.ds === name, onclick: () => set({ ds: filters.ds === name ? "" : name }) }))).children);
    reset.disabled = filters.q === "" && filters.ds === "" && FACETS.every(([key]) => filters[key].size === 0);
  }

  function buildScale() {
    const metric = MODES[filters.mode].metrics[filters.metric];
    if (filters.mode === "statistics" || metric.category) {
      return [];
    }
    const { max } = getScale(filters);
    return [element("div", { class: "scale" }, metric.format(0), ...Array.from({ length: COLOR_STEPS }, (_, step) => element("i", { class: `b${step}` })), metric.format(max) + (SCALE_UNITS[filters.metric] ?? ""))];
  }

  function drawResults() {
    const mode = MODES[filters.mode];
    const metric = mode.metrics[filters.metric];
    const title = Object.keys(mode.metrics).length > 1 ? `${mode.label}: ${metric.label}` : mode.label;
    let content;
    if (filters.mode === "statistics") {
      const keep = (list) => list.filter((s) => matches(s, filters));
      content = buildStatistics({
        section: filters.metric,
        solutions: keep(deployed),
        measured: keep(entries.measured),
        experts: keep(entries.resources.filter((e) => e.is_expert)),
        onOpen: open,
      });
    } else {
      const shown = entries[filters.mode].filter((s) => matches(s, filters));
      const look = { focused: filters.nf.size === 1, opens: true };
      content = shown.length === 0 ? element("p", { class: "notice" }, "Nothing matches these filters.") : buildGrid(shown, filters.mode, getScale(filters), look);
    }
    clear(
      page,
      element(
        "div",
        { class: "layout" },
        element(
          "div",
          { class: "results" },
          element("div", { class: "results-head" }, element("h1", {}, title), element("div", { class: "head-end" }, ...buildScale())),
          ...Object.entries(unreadable).map(([name, error]) => element("div", { class: "error" }, `${name}: ${error}`)),
          content,
        ),
      ),
    );
  }

  function redraw() {
    history.replaceState(null, "", writeFilters(filters));
    const scroll = page.scrollTop;
    drawResults();
    drawViews();
    drawFilters();
    page.scrollTop = scroll;
  }

  redraw();
  page.scrollTop = 0;
}

// ---- One solution

function buildPanel(title, ...content) {
  return element("div", { class: "panel" }, element("h2", {}, title), ...content);
}

// A solution made for no workload in particular was measured under all of them.
function buildMeasuredPanel(solution) {
  const measured = solution.churn_fpm === null ? entries.measured.filter((e) => e.name === solution.name) : [];
  if (measured.length === 0) {
    return [];
  }
  const { metrics } = MODES.measured;
  const max = Math.max(...entries.measured.map((e) => e.measured.pps));
  return [buildPanel("Measured throughput (Mpps)", buildHeatmap(measured, measured, { metric: metrics.measured, max }, {}), ...(notes[solution.nf] ? [element("p", { class: "muted" }, notes[solution.nf])] : []))];
}

function buildUtilization(resources) {
  if (!resources) {
    return element("p", { class: "muted" }, "This solution has no resource report.");
  }
  const sorted = Object.entries(resources).sort((a, b) => b[1] - a[1]);
  const used = sorted.filter(([, value]) => value > 0);
  const unused = sorted.filter(([, value]) => value === 0).map(([name]) => name);
  const bars = used.flatMap(([name, value]) => [element("span", {}, name), element("div", { class: "track" }, element("i", { style: `width: ${100 * value}%` })), element("output", {}, formatPercent(value))]);
  return element("div", { class: "utilization" }, element("div", { class: "bars" }, ...bars), ...(unused.length > 0 ? [element("p", { class: "muted small" }, `Unused, at 0%: ${unused.join(", ")}.`)] : []));
}

async function showSolutionOverview(page, solution) {
  const sameProgram = solutions.filter((s) => s.nf === solution.nf && s.program === solution.program && s.name !== solution.name);
  const utilization = buildPanel("Switch utilization", element("p", { class: "muted" }, "Loading…"));
  clear(
    page,
    element(
      "div",
      { class: "overview" },
      buildPanel(
        "Solution",
        facts([
          ["Measured throughput", solution.measured ? formatMeasuredRate(solution.measured.pps) : null],
          [`Its ${solution.measured?.runs} runs`, solution.measured?.runs > 1 ? `${formatMeasuredMpps(solution.measured.min_pps)} – ${formatMeasuredMpps(solution.measured.max_pps)} Mpps` : null],
          ["Predicted throughput", formatRate(solution.tput_pps)],
          ["Recirculations", solution.recirculations],
          ["Workload", describeWorkload(solution)],
          ["Profile", solution.profile],
          ["BDD nodes", solution.bdd_nodes],
          ["Search steps", solution.search_steps],
          ["Backtracks", solution.backtracks],
          ["Search time", `${formatCount(solution.search_seconds, 0)} s`],
        ]),
        element("h3", {}, "Data structures"),
        element("div", { class: "chips" }, ...solution.data_structures.map((ds) => element("span", {}, ds))),
      ),
      ...buildMeasuredPanel(solution),
      utilization,
      buildPanel(
        `Program ${getProgramLetter(solution)}`,
        element("p", { class: "muted" }, sameProgram.length === 0 ? "No other solution has this P4 program." : "The same P4 program is also the solution for:"),
        element("div", { class: "chips" }, ...sameProgram.map((s) => element("span", {}, s.churn_fpm === null ? s.name : `${formatChurn(s.churn_fpm)} fpm, s=${s.skew}`))),
      ),
    ),
  );
  const resources = await fetchJson(`api/solutions/${encodeURIComponent(solution.name)}/utilization`);
  clear(utilization, element("h2", {}, "Switch utilization"), buildUtilization(resources));
}

// The board of a solution, the same on each of its pages: which page to show, and its files.
function drawSolutionBoard(solution, tab) {
  const pages = TABS.filter(([key]) => key === "overview" || solution.files.includes(key)).map(([key, label]) => ({
    label,
    current: key === tab,
    onclick: () => (location.hash = linkTo(solution, key)),
  }));
  const url = `api/solutions/${encodeURIComponent(solution.name)}`;
  const files = TABS.filter(([key]) => key !== "overview" && solution.files.includes(key)).flatMap(([key, label]) => [
    element("span", {}, label),
    element("span", { class: "links" }, ...(GRAPHS[key] ? [element("a", { href: `${url}/graph/${key}`, download: `${solution.name}-${key}.svg` }, "SVG")] : []), element("a", { href: `${url}/file/${key}`, target: "_blank" }, GRAPHS[key] ? "dot" : "raw")),
  ]);
  clear(
    board,
    buildHome(),
    group("Show", viewList(pages)),
    group("Files", element("div", { class: "files" }, ...files)),
  );
}

// Finding in a graph or a file, and moving about a graph, belong to what they act on: a bar over it.
function buildToolbar(isGraph) {
  const find = {
    input: element("input", { type: "search", "aria-label": "Find" }),
    previous: element("button", { "aria-label": "Previous match", title: "Previous match (Shift+Enter)" }, "↑"),
    next: element("button", { "aria-label": "Next match", title: "Next match (Enter)" }, "↓"),
    count: element("span", { class: "count", role: "status" }),
  };
  const move = isGraph ? { zoomOut: element("button", { "aria-label": "Zoom out" }, "−"), zoomIn: element("button", { "aria-label": "Zoom in" }, "+"), fit: element("button", {}, "Fit"), toSolution: element("button", { hidden: true }, "Go to the solution") } : null;
  const bar = element(
    "div",
    { class: "toolbar" },
    element("div", { class: "finder" }, find.input, find.previous, find.next, find.count),
    ...(move ? [element("div", { class: "mover" }, ...Object.values(move))] : []),
  );
  return { bar, find, move };
}

async function showSolution(name, tab, target) {
  const solution = solutions.find((s) => s.name === name);
  if (!solution || !TABS.some(([key]) => key === tab)) {
    clear(board, buildHome());
    showError(page, `There is no ${tab} of a solution called ${name}.`);
    return;
  }
  document.title = `${solution.nf_label} ${solution.system} ${TABS.find(([key]) => key === tab)[1]} · ${NAME}`;
  drawSolutionBoard(solution, tab);
  const tools = {};
  // Like the overview's plots, every page of a solution says what it shows: the solution, and its workload if it has one.
  tools.head = { size: element("span", { class: "size" }), legend: element("div", { class: "head-end" }) };
  const body = element("div", { class: "page-body" });
  const title = `${solution.nf_label}, ${solution.system}${solution.churn_fpm === null ? "" : `, ${describeWorkload(solution)}`}`;
  clear(
    page,
    element("div", { class: "results-head solution-head" }, element("div", { class: "titles" }, element("h1", {}, title), element("p", { class: "muted" }, TABS.find(([key]) => key === tab)[1], tools.head.size)), tools.head.legend),
    body,
  );
  page.scrollTop = 0;

  const go = (toTab, toTarget) => (location.hash = linkTo(solution, toTab, toTarget));
  if (tab === "overview") {
    await showSolutionOverview(body, solution);
  } else if (tab === "report") {
    closeTab = await openReport(body, solution);
  } else {
    const { bar, find, move } = buildToolbar(Boolean(GRAPHS[tab]));
    const content = element("div", { class: "page-content" });
    clear(body, bar, content);
    Object.assign(tools, { find, move });
    closeTab = GRAPHS[tab] ? await openGraph(content, tools, solution, tab, GRAPHS[tab], target, go) : await openCode(content, tools, solution, tab, target, go);
  }
}

async function route() {
  closeTab();
  closeTab = () => {};
  const [path, query = ""] = location.hash.slice(1).split("?");
  const [, kind, name, tab = "overview"] = path.split("/");
  page.classList.toggle("fill", kind === "solution" && tab !== "overview");
  page.classList.toggle("document", kind !== "solution" || tab === "overview" || tab === "report");
  try {
    if (kind === "solution") {
      await showSolution(decodeURIComponent(name), tab, new URLSearchParams(query));
    } else {
      showOverview(query);
    }
  } catch (error) {
    showError(page, error.message);
  }
}

function nameProgram(position) {
  return (position >= 26 ? nameProgram(Math.floor(position / 26) - 1) : "") + String.fromCharCode(65 + (position % 26));
}

function arrangeEntries(evaluation) {
  deployed = solutions.filter((s) => !isGalliumPrediction(s));
  const predictedPerWorkload = new Set(solutions.filter(isGalliumPrediction).map((s) => s.nf));
  entries.predicted = solutions.filter((s) => !(s.system === "Gallium" && s.churn_fpm === null && predictedPerWorkload.has(s.nf)));
  entries.search = deployed;
  entries.design = deployed;
  entries.statistics = deployed;
  entries.resources = deployed;
  if (!evaluation) {
    return;
  }

  const nothing = { name: null, is_expert: true, flows: null, heuristic: null, churn_fpm: null, skew: null, program: null, tput_pps: null, recirculations: null, search_steps: null, search_seconds: null, data_structures: [] };
  const experts = evaluation.experts.map((expert) => ({ ...nothing, ...expert }));
  entries.measured = evaluation.measurements.flatMap((measured) => {
    const { nf, system, churn_fpm, skew } = measured;
    const candidates = [...deployed, ...experts].filter((s) => s.nf === nf && s.system === system);
    const exact = candidates.find((s) => s.churn_fpm === churn_fpm && s.skew === skew);
    if (exact) {
      exact.measured = measured;
      return [exact];
    }
    // One solution for every workload: its prediction is for another one.
    const agnostic = candidates.find((s) => s.churn_fpm === null);
    return agnostic ? [{ ...agnostic, churn_fpm, skew, tput_pps: null, measured }] : [];
  });

  const position = new Map([...new Set(solutions.map((s) => s.nf))].map((nf, i) => [nf, i]));
  const byNf = (a, b) => position.get(a.nf) - position.get(b.nf) || Number(a.is_expert ?? false) - Number(b.is_expert ?? false);
  entries.measured.sort(byNf);
  entries.resources = [...deployed, ...experts].sort(byNf);
  notes = evaluation.notes;
}

async function start() {
  let evaluation;
  try {
    ({ solutions, errors: unreadable, evaluation } = await fetchJson("api/solutions"));
  } catch (error) {
    showError(page, error.message);
    return;
  }
  arrangeEntries(evaluation);
  // Gallium's per-workload runs come last, so that they never shift the letters of the solutions themselves.
  for (const { nf, program } of [...deployed, ...solutions.filter(isGalliumPrediction)]) {
    const ofNf = programs.get(nf) ?? programs.set(nf, new Map()).get(nf);
    if (program !== null && !ofNf.has(program)) {
      ofNf.set(program, nameProgram(ofNf.size));
    }
  }
  addEventListener("hashchange", route);
  route();
}

start();
