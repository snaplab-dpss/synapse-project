import { openGraph } from "./graph.js";
import { openCode } from "./code.js";
import { buildStatistics } from "./stats.js";
import { clear, element, fetchJson, formatChurn, formatCount, formatPercent, formatRate, showError } from "./common.js";

const top = document.getElementById("top");
const page = document.getElementById("page");
const tooltip = document.getElementById("tooltip");

const formatMpps = (pps) => (pps > 0 && pps < 5e4 ? "<0.1" : formatCount(pps / 1e6, pps < 1e7 ? 1 : 0));
const formatPercentPoints = (value) => formatCount(100 * value, 1); // in a cell, where the scale has the unit
const formatSeconds = (seconds) => formatCount(seconds, 0);

// What the overview can show. Both kinds of performance share a colour scale, so that they compare.
const MODES = {
  statistics: {
    label: "Statistics",
    description: "Overall numbers and charts over every solution the filters keep: how the systems compare, how good Synapse's predictions are, and what its solutions and search look like.",
    metrics: { statistics: { label: "Statistics" } },
  },
  measured: {
    label: "Measured performance",
    description: "Throughput measured on the testbed, in Mpps: the mean of every run. 0 means that none of the rates tried was sustained.",
    metrics: { measured: { label: "Throughput", value: (e) => e.measured?.pps ?? null, format: formatMpps } },
  },
  predicted: {
    label: "Predicted performance",
    description: "Throughput Synapse estimated for each solution under the workload it was generated for, in Mpps.",
    metrics: { predicted: { label: "Throughput", value: (e) => e.tput_pps, format: formatMpps } },
  },
  resources: {
    label: "Resource utilization",
    description: "Share of the switch's resources each P4 program uses, in %, as the compiler reports it.",
    metrics: {
      stages: { label: "Pipeline stages", value: (e) => e.stages, format: formatPercent, formatCell: formatPercentPoints, max: 1 },
      sram: { label: "SRAM", value: (e) => e.sram, format: formatPercent, formatCell: formatPercentPoints },
      vliw: { label: "VLIW", value: (e) => e.vliw, format: formatPercent, formatCell: formatPercentPoints },
      all: { label: "Mean of all resources", value: (e) => e.all_resources, format: formatPercent, formatCell: formatPercentPoints },
    },
  },
  design: {
    label: "Design",
    description: "What each solution is made of.",
    metrics: {
      datastructures: {
        label: "Data structures",
        description: "The data structures each solution implements the NF's state with. Cells of the same colour use the same ones.",
        category: (e) => e.data_structures.join(", "),
      },
      program: {
        label: "P4 program",
        description: "Cells with the same letter run the same P4 program, so their solutions differ only in names and comments.",
        category: (e) => e.program,
        name: getProgramLetter,
      },
      recirculations: { label: "Recirculations", description: "Recirculations in each solution's execution plan.", value: (e) => e.recirculations, format: String },
    },
  },
  search: {
    label: "Search",
    description: "The search that found each solution.",
    metrics: {
      time: { label: "Time", description: "Time Synapse took to find each solution, in seconds.", value: (e) => e.search_seconds, format: formatSeconds },
      steps: { label: "Steps", description: "Search steps Synapse took to find each solution.", value: (e) => e.search_steps, format: String },
      backtracks: { label: "Backtracks", description: "Times the search went back to an earlier plan.", value: (e) => e.backtracks, format: String },
    },
  },
};
const CATEGORY_COLORS = 8; // beyond the palette's distinguishable colours, a category is grey, and its label tells it apart
const COLOR_STEPS = 7;
const SCALE_UNITS = { measured: " Mpps", predicted: " Mpps", time: " s" };

const TAB_DESCRIPTIONS = {
  overview: "What this solution is, how fast it is, and how much of the switch it uses.",
  ep: "The execution plan: how the solution carries out each operation of the NF, and where, on the switch or on the controller. Each node is one step, from the packet's arrival at the top.",
  bdd: "The NF as Synapse receives it, a tree of its operations: a branch for each condition, and a path for each way a packet can go. The colour of a node shows how many packets reach it in the profile.",
  ss: "The search space: every plan Synapse built while looking for this solution, each a step further than the plan it came from. Green borders mark the path to the solution.",
  p4: "The P4 program the switch runs. Its comments name the plan and BDD nodes each part comes from: click them to see those nodes.",
  controller: "The C++ program the switch's controller runs, for the packets the switch sends it.",
  report: "Synapse's report of the search that found this solution.",
  resources: "The compiler's report of what the P4 program uses, stage by stage.",
};

const TABS = [
  ["overview", "Overview"],
  ["ep", "Execution plan"],
  ["bdd", "BDD"],
  ["ss", "Search space"],
  ["p4", "P4"],
  ["controller", "Controller"],
  ["report", "Report"],
  ["resources", "Resources"],
];
const GRAPHS = { ep: "execution plan", bdd: "BDD", ss: "search space" };

const EXPERT = "Expert";
const FACETS = [
  ["nf", "NF", (s) => s.nf, (s) => s.nf_label],
  ["system", "System", (s) => (s.is_expert ? EXPERT : s.system), (s) => (s.is_expert ? EXPERT : s.system)],
  ["churn", "Churn", (s) => s.churn_fpm, (s) => formatChurn(s.churn_fpm)],
  ["skew", "Skew", (s) => s.skew, (s) => String(s.skew)],
];

let solutions = [];
let unreadable = {};
let entries = { statistics: [], measured: [], predicted: [], resources: [], design: [], search: [] }; // by mode: what its cells stand for
let notes = {};
let programs = new Map(); // NF -> program -> letter
let overviewHash = "#/";
let closeTab = () => {};

// ---- Filters, kept in the URL so that a view can be shared

// The statistics come last: the heatmaps are what one opens the page for.
function getModes() {
  const modes = Object.keys(MODES).filter((mode) => entries[mode].length > 0);
  return [...modes.filter((mode) => mode !== "statistics"), ...modes.filter((mode) => mode === "statistics")];
}

function showChartTooltip(event, title, facts) {
  if (!event) {
    hideTooltip();
    return;
  }
  clear(tooltip, element("strong", {}, title), element("dl", {}, ...facts.flatMap(([name, value]) => [element("dt", {}, name), element("dd", {}, value)])));
  tooltip.hidden = false;
  const box = tooltip.getBoundingClientRect();
  const anchor = event.target.getBoundingClientRect();
  tooltip.style.left = `${Math.max(8, Math.min(anchor.left + anchor.width / 2 - box.width / 2, innerWidth - box.width - 8))}px`;
  tooltip.style.top = `${anchor.bottom + box.height + 12 > innerHeight ? Math.max(8, anchor.top - box.height - 6) : anchor.bottom + 6}px`;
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

function describeEntry(entry) {
  const facts = [];
  const add = (name, value, format) => value !== null && value !== undefined && facts.push([name, format(value)]);
  add("Measured", entry.measured?.pps, formatRate);
  if (entry.measured && entry.measured.runs > 1) {
    facts.push([`Its ${entry.measured.runs} runs`, `${formatMpps(entry.measured.min_pps)} – ${formatMpps(entry.measured.max_pps)} Mpps`]);
  }
  add("Predicted", entry.tput_pps, formatRate);
  for (const metric of Object.values(MODES.resources.metrics)) {
    add(metric.label, metric.value(entry), metric.format);
  }
  add("Recirculations", entry.recirculations, String);
  add("Search time", entry.search_seconds, (seconds) => `${formatSeconds(seconds)} s`);
  add("Search steps", entry.search_steps, String);
  add("Program", getProgramLetter(entry) || null, String);
  add("Data structures", entry.data_structures.length > 0 ? entry.data_structures.join(", ") : null, String);
  return facts;
}

function showTooltip(event, entry) {
  clear(
    tooltip,
    element("strong", {}, `${entry.nf_label}, ${entry.system}`),
    element("div", { class: "muted" }, describeWorkload(entry)),
    element("dl", {}, ...describeEntry(entry).flatMap(([name, value]) => [element("dt", {}, name), element("dd", {}, value)])),
  );
  tooltip.hidden = false;
  const box = tooltip.getBoundingClientRect();
  const anchor = event.currentTarget.getBoundingClientRect();
  tooltip.style.left = `${Math.max(8, Math.min(anchor.left, innerWidth - box.width - 8))}px`;
  tooltip.style.top = `${anchor.bottom + box.height + 12 > innerHeight ? Math.max(8, anchor.top - box.height - 6) : anchor.bottom + 6}px`;
}

function hideTooltip() {
  tooltip.hidden = true;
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

function buildCell(solution, scale, single = false) {
  const [look, text] = getCellLook(solution, scale);
  return element(
    solution.name ? "a" : "span",
    {
      class: `cell ${look} ${single ? "single" : ""}`,
      ...(solution.name ? { href: linkTo(solution) } : { tabindex: "0" }),
      "aria-label": `${solution.nf_label}, ${solution.system}, ${describeWorkload(solution)}: ${scale.metric.label} ${text}`,
      onmouseenter: (event) => showTooltip(event, solution),
      onfocus: (event) => showTooltip(event, solution),
      onmouseleave: hideTooltip,
      onblur: hideTooltip,
    },
    element("span", {}, text),
  );
}

function buildHeatmap(shown, all, scale) {
  const churns = [...new Set(all.map((s) => s.churn_fpm))].sort((a, b) => b - a);
  const skews = [...new Set(all.map((s) => s.skew))].sort((a, b) => a - b);
  const at = new Map(shown.map((s) => [`${s.churn_fpm} ${s.skew}`, s]));
  const rows = churns.map((churn, i) =>
    element(
      "tr",
      {},
      ...(i === 0 ? [element("th", { class: "axis", rowspan: churns.length }, element("span", {}, "Churn (fpm)"))] : []),
      element("th", { scope: "row" }, formatChurn(churn)),
      ...skews.map((skew) => {
        const solution = at.get(`${churn} ${skew}`);
        return element("td", {}, solution ? buildCell(solution, scale) : element("span", { class: "cell empty" }));
      }),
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

function buildSystem(system, shown, all, mode, scale) {
  const workloadAgnostic = shown.filter((s) => s.churn_fpm === null);
  const groups = Map.groupBy(
    shown.filter((s) => s.churn_fpm !== null),
    (s) => `${s.flows} ${s.heuristic}`,
  );
  const count = new Set(shown.map((s) => s.program)).size;
  const isAgnostic = workloadAgnostic.length === shown.length;
  const isForOneWorkload = mode === "predicted" && isAgnostic && shown.length === 1;
  const note = isForOneWorkload ? describePrediction(shown[0]) : shown[0].is_expert ? "expert solution" : isAgnostic || system === "Gallium" ? "one solution for every workload" : `${shown.length} workloads, ${count} ${count === 1 ? "program" : "programs"}`;
  return element(
    "div",
    { class: "system" },
    element("h3", {}, system, element("span", {}, note)),
    ...workloadAgnostic.map((s) => element("div", {}, buildCell(s, scale, true))),
    ...[...groups.values()].flatMap((group) => {
      const { flows, heuristic } = group[0];
      const title = groups.size > 1 ? [element("div", { class: "muted" }, `${formatCount(flows, 0)} flows, ${heuristic}`)] : [];
      return [...title, buildHeatmap(group, all.filter((s) => s.flows === flows && s.heuristic === heuristic && s.system === system), scale)];
    }),
  );
}

function buildLegend(categories, metric, all) {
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

function buildGrid(shown, mode, metricScale) {
  const cards = [...Map.groupBy(shown, (s) => s.nf).values()].map((ofNf) => {
    const all = entries[mode].filter((s) => s.nf === ofNf[0].nf);
    const categories = metricScale.metric.category ? getCategories(metricScale.metric, all) : null;
    const scale = { ...metricScale, categories };
    const name = ofNf[0].nf_name === ofNf[0].nf_label ? "" : ofNf[0].nf_name;
    return element(
      "section",
      { class: "card" },
      element("header", {}, element("h2", {}, ofNf[0].nf_label), element("span", { class: "muted" }, name)),
      ...[...Map.groupBy(ofNf, (s) => s.system)].map(([system, ofSystem]) => buildSystem(system, ofSystem, all, mode, scale)),
      ...(categories ? buildLegend(categories, metricScale.metric, all) : []),
      ...(mode === "measured" && notes[ofNf[0].nf] ? [element("p", { class: "muted" }, notes[ofNf[0].nf])] : []),
    );
  });
  return element("div", { class: "cards" }, ...cards);
}

function showOverview(query) {
  const filters = readFilters(query);
  document.title = "Synthesized solutions";

  const results = element("div", { class: "results-area" });
  const facets = element("div", { class: "facets" });
  const search = element("input", {
    type: "search",
    value: filters.q,
    placeholder: "e.g. kvs churn:1M",
    "aria-label": "Search solutions",
    title: "Any word, or a property: nf:, system:, churn:, skew:, ds:",
    oninput: () => {
      filters.q = search.value;
      redraw();
    },
  });

  const set = (change) => {
    Object.assign(filters, change);
    redraw();
  };

  function toggle(key, value) {
    filters[key].has(value) ? filters[key].delete(value) : filters[key].add(value);
    redraw();
  }

  function drawFacets() {
    const offered = entries[filters.mode];
    const groups = FACETS.map(([key, label, value, name]) => {
      const options = new Map(offered.filter((s) => value(s) !== null).map((s) => [String(value(s)), name(s)]));
      const ordered = key === "churn" || key === "skew" ? [...options].sort((a, b) => a[0] - b[0]) : [...options];
      const buttons = ordered.map(([option, text]) => element("button", { "aria-pressed": String(filters[key].has(option)), onclick: () => toggle(key, option) }, text));
      return element("div", { class: `facet by-${key}`, role: "group", "aria-label": label }, element("h3", {}, key === "churn" ? "Churn (flows per minute)" : label), element("div", { class: "options" }, ...buttons));
    });
    const dataStructures = [...new Set(solutions.flatMap((s) => s.data_structures))].sort();
    const ds = element(
      "select",
      { "aria-label": "Data structure", onchange: () => set({ ds: ds.value }) },
      element("option", { value: "" }, "Any"),
      ...dataStructures.map((name) => element("option", { value: name, selected: filters.ds === name }, name)),
    );
    const isFiltered = filters.q !== "" || filters.ds !== "" || FACETS.some(([key]) => filters[key].size > 0);
    const reset = element("button", { disabled: !isFiltered, onclick: () => (location.hash = writeFilters({ mode: filters.mode, metric: filters.metric })) }, "Clear filters");
    clear(facets, ...groups, element("div", { class: "facet" }, element("h3", {}, "Data structure"), ds), reset);
  }

  function buildModes() {
    const modes = getModes().map((mode) => element("button", { role: "tab", "aria-selected": String(mode === filters.mode), onclick: () => set({ mode, metric: Object.keys(MODES[mode].metrics)[0] }) }, MODES[mode].label));
    return element("div", { class: "modes", role: "tablist", "aria-label": "What to show" }, ...modes);
  }

  function redraw() {
    overviewHash = writeFilters(filters);
    history.replaceState(null, "", overviewHash);
    drawFacets();

    const mode = MODES[filters.mode];
    const metric = mode.metrics[filters.metric];
    if (filters.mode === "statistics") {
      const keep = (list) => list.filter((s) => matches(s, filters));
      const counted = `${keep(solutions).length} of ${solutions.length} solutions`;
      clear(
        results,
        buildModes(),
        buildAbout(mode.label, mode.description),
        element("div", { class: "summary" }, element("span", { class: "muted", role: "status" }, counted)),
        buildStatistics({ solutions: keep(solutions), measured: keep(entries.measured), experts: keep(entries.resources.filter((e) => e.is_expert)), tooltip: showChartTooltip }),
      );
      return;
    }
    const isThroughput = filters.mode === "measured" || filters.mode === "predicted";
    const values = metric.category ? [] : isThroughput ? [...entries.measured.map((e) => e.measured.pps), ...entries.predicted.map((e) => e.tput_pps)] : entries[filters.mode].map(metric.value);
    const max = metric.max ?? Math.max(0, ...values.filter((v) => v !== null));
    const shown = entries[filters.mode].filter((s) => matches(s, filters));

    const choice = (key, options) => element("div", { class: "options" }, ...options.map(([value, label]) => element("button", { "aria-pressed": String(filters[key] === value), onclick: () => set({ [key]: value }) }, label)));
    const metrics = Object.entries(mode.metrics);
    const scale = metric.category
      ? []
      : [element("div", { class: "scale" }, metric.format(0), ...Array.from({ length: COLOR_STEPS }, (_, step) => element("i", { class: `b${step}` })), metric.format(max) + (SCALE_UNITS[filters.metric] ?? ""))];
    const counted = `${shown.length} of ${entries[filters.mode].length} ${filters.mode === "measured" ? "measurements" : "solutions"}`;

    clear(
      results,
      buildModes(),
      buildAbout(metrics.length > 1 ? `${mode.label}: ${metric.label}` : mode.label, metric.description ?? mode.description),
      element(
        "div",
        { class: "summary" },
        ...(metrics.length > 1 ? [choice("metric", metrics.map(([key, { label }]) => [key, label]))] : []),
        ...scale,
        element("span", { class: "muted", role: "status" }, counted),
      ),
      ...Object.entries(unreadable).map(([name, error]) => element("div", { class: "error" }, `${name}: ${error}`)),
      shown.length === 0 ? element("p", { class: "notice" }, "Nothing matches these filters.") : buildGrid(shown, filters.mode, { metric, max }),
    );
  }

  const sidebar = element("details", { class: "sidebar", open: !matchMedia("(max-width: 760px)").matches }, element("summary", {}, "Filters"), element("div", { class: "facet" }, element("h3", {}, "Search"), search), facets);
  clear(top, element("div", { class: "row" }, element("h1", {}, "Synthesized solutions")));
  clear(page, element("div", { class: "browser" }, sidebar, results));
  redraw();
}

// ---- One solution

export function buildAbout(title, description) {
  return element("div", { class: "about" }, element("h2", {}, title), element("p", {}, description));
}

function buildFacts(facts) {
  return element("dl", { class: "facts" }, ...facts.filter(([, value]) => value !== null).flatMap(([name, value]) => [element("dt", {}, name), element("dd", {}, String(value))]));
}

// A solution made for no workload in particular was measured under all of them.
function buildMeasuredPanel(solution) {
  const measured = solution.churn_fpm === null ? entries.measured.filter((e) => e.name === solution.name) : [];
  if (measured.length === 0) {
    return [];
  }
  const { metrics } = MODES.measured;
  const max = Math.max(...entries.measured.map((e) => e.measured.pps));
  return [element("div", { class: "panel" }, element("h2", {}, "Measured throughput (Mpps)"), buildHeatmap(measured, measured, { metric: metrics.measured, max }), ...(notes[solution.nf] ? [element("p", { class: "muted" }, notes[solution.nf])] : []))];
}

async function showSolutionOverview(solution, content) {
  const sameProgram = solutions.filter((s) => s.nf === solution.nf && s.program === solution.program && s.name !== solution.name);
  const utilization = element("div", { class: "panel" }, element("h2", {}, "Switch utilization"), element("p", { class: "muted" }, "Loading…"));
  clear(
    content,
    element(
      "div",
      { class: "overview" },
      element(
        "div",
        { class: "panel" },
        element("h2", {}, "Solution"),
        buildFacts([
          ["Measured throughput", solution.measured ? formatRate(solution.measured.pps) : null],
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
        element("div", { class: "chips" }, ...solution.data_structures.map((ds) => element("a", { href: `#/?ds=${encodeURIComponent(ds)}` }, ds))),
      ),
      ...buildMeasuredPanel(solution),
      utilization,
      element(
        "div",
        { class: "panel" },
        element("h2", {}, `Program ${getProgramLetter(solution)}`),
        element("p", { class: "muted" }, sameProgram.length === 0 ? "No other solution has this P4 program." : "The same P4 program is also the solution for:"),
        element("div", { class: "chips" }, ...sameProgram.map((s) => element("a", { href: linkTo(s) }, s.churn_fpm === null ? s.name : `${formatChurn(s.churn_fpm)} fpm, s=${s.skew}`))),
      ),
    ),
  );

  const resources = await fetchJson(`api/solutions/${encodeURIComponent(solution.name)}/utilization`);
  const bars = Object.entries(resources ?? {})
    .sort((a, b) => b[1] - a[1])
    .flatMap(([name, value]) => [element("span", {}, name), element("div", { class: "track" }, element("i", { style: `width: ${100 * value}%` })), element("output", {}, formatPercent(value))]);
  clear(utilization, element("h2", {}, "Switch utilization"), resources ? element("div", { class: "bars" }, ...bars) : element("p", { class: "muted" }, "This solution has no resource report."));
}

function findNeighbour(solution, system) {
  const candidates = solutions.filter((s) => s.nf === solution.nf && s.system === system);
  return candidates.find((s) => s.churn_fpm === solution.churn_fpm && s.skew === solution.skew) ?? candidates[0];
}

function buildSolutionHeader(solution, tab) {
  const others = [...new Set(solutions.filter((s) => s.nf === solution.nf && s.system !== solution.system).map((s) => s.system))];
  const siblings = solutions.filter((s) => s.nf === solution.nf && s.system === solution.system);
  const go = (s) => (location.hash = linkTo(s, tab));
  const workload = element(
    "select",
    { "aria-label": "Workload", onchange: () => go(siblings[workload.selectedIndex]) },
    ...siblings.map((s) => element("option", { selected: s === solution }, `${describeWorkload(s)} (${getProgramLetter(s)})`)),
  );
  const tabs = TABS.filter(([key]) => key === "overview" || solution.files.includes(key)).map(([key, label]) =>
    element("button", { role: "tab", "aria-selected": String(key === tab), onclick: () => (location.hash = linkTo(solution, key)) }, label),
  );
  clear(
    top,
    element(
      "div",
      { class: "row" },
      element("a", { href: overviewHash }, "← All solutions"),
      element("h1", {}, `${solution.nf_label}, ${solution.system}`),
      siblings.length > 1 ? workload : element("span", { class: "muted" }, describeWorkload(solution)),
      ...others.map((system) => element("button", { onclick: () => go(findNeighbour(solution, system)) }, `See ${system}'s`)),
    ),
    element("div", { class: "tabs", role: "tablist" }, ...tabs),
  );
}

async function showSolution(name, tab, target) {
  const solution = solutions.find((s) => s.name === name);
  if (!solution || !TABS.some(([key]) => key === tab)) {
    clear(top, element("a", { href: overviewHash }, "← All solutions"));
    showError(page, `There is no ${tab} of a solution called ${name}.`);
    return;
  }
  document.title = `${solution.nf_label} ${solution.system} ${TABS.find(([key]) => key === tab)[1]}`;
  buildSolutionHeader(solution, tab);

  top.append(buildAbout(TABS.find(([key]) => key === tab)[1], TAB_DESCRIPTIONS[tab]));

  const go = (toTab, toTarget) => (location.hash = linkTo(solution, toTab, toTarget));
  if (tab === "overview") {
    await showSolutionOverview(solution, page);
  } else if (GRAPHS[tab]) {
    closeTab = await openGraph(page, solution, tab, GRAPHS[tab], target, go);
  } else {
    closeTab = await openCode(page, solution, tab, target, go);
  }
}

async function route() {
  closeTab();
  closeTab = () => {};
  hideTooltip();
  const [path, query = ""] = location.hash.slice(1).split("?");
  const [, kind, name, tab = "overview"] = path.split("/");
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
  entries.predicted = solutions;
  entries.search = solutions;
  entries.design = solutions;
  entries.statistics = solutions;
  entries.resources = solutions;
  if (!evaluation) {
    return;
  }

  const nothing = { name: null, is_expert: true, flows: null, heuristic: null, churn_fpm: null, skew: null, program: null, tput_pps: null, recirculations: null, search_steps: null, search_seconds: null, data_structures: [] };
  const experts = evaluation.experts.map((expert) => ({ ...nothing, ...expert }));
  entries.measured = evaluation.measurements.flatMap((measured) => {
    const { nf, system, churn_fpm, skew } = measured;
    const candidates = [...solutions, ...experts].filter((s) => s.nf === nf && s.system === system);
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
  entries.resources = [...solutions, ...experts].sort(byNf);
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
  for (const { nf, program } of solutions) {
    const ofNf = programs.get(nf) ?? programs.set(nf, new Map()).get(nf);
    if (program !== null && !ofNf.has(program)) {
      ofNf.set(program, nameProgram(ofNf.size));
    }
  }
  addEventListener("hashchange", route);
  route();
}

start();
