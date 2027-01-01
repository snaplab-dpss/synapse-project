import { boxPlot, dataTable, horizontalBars, legend, quantile, scatter } from "./charts.js";
import { element, formatChurn, formatCount, formatPercent } from "./common.js";

// Below the slowest rate the testbed tries, a solution counts as this fast, as in the paper's comparison.
const FLOOR_PPS = 1e6;
const SYSTEMS = [
  { key: "Tessera", label: "Tessera", colour: "var(--k0)" },
  { key: "Gallium", label: "Gallium", colour: "var(--k1)" },
  { key: "Expert", label: "Expert", colour: "var(--k2)" },
];

export const STATISTICS_SECTIONS = {
  performance: { label: "Performance" },
  prediction: { label: "Predictions" },
  design: { label: "Design" },
  resources: { label: "Resources" },
  search: { label: "Search" },
};

export const RESOURCE_METRICS = { all_resources: "Mean of all resources", stages: "Pipeline stages", sram: "SRAM", vliw: "VLIW" };

const mean = (values) => values.reduce((sum, v) => sum + v, 0) / values.length;
const median = (values) => {
  const sorted = [...values].sort((a, b) => a - b);
  const middle = Math.floor(sorted.length / 2);
  return sorted.length % 2 ? sorted[middle] : (sorted[middle - 1] + sorted[middle]) / 2;
};
const formatMpps = (pps) => formatCount(pps / 1e6, 0);
const systemOf = (entry) => (entry.is_expert ? "Expert" : entry.system);
const groupBy = (items, key) => Map.groupBy(items, key);

function summarize(values) {
  return values.length === 0 ? null : { value: mean(values), low: Math.min(...values), high: Math.max(...values), count: values.length };
}

function panel(title, ...content) {
  return element("section", { class: "panel" }, element("h2", {}, title), ...content);
}

function tile(value, label, note) {
  return element("div", { class: "tile" }, element("strong", {}, value), element("span", {}, label), ...(note ? [element("small", { class: "muted" }, note)] : []));
}

// Like the paper: a workload counts only if every run sustained traffic.
const isSustained = (e) => e.measured.runs_pps.every((pps) => pps > 0);

// The speedup of each workload, averaged per NF, then over the NFs, as tools/paper/get_synapse_gallium_comparison.py does.
function getSpeedup(measured) {
  const byNf = groupBy(
    measured.filter((e) => !e.is_expert),
    (e) => e.nf,
  );
  const perNf = [...byNf.values()].flatMap((ofNf) => {
    const floored = (e) => mean(e.measured.runs_pps.map((pps) => Math.max(pps, FLOOR_PPS)));
    const at = (system) => new Map(ofNf.filter((e) => e.system === system).map((e) => [`${e.churn_fpm} ${e.skew}`, floored(e)]));
    const [tessera, gallium] = [at("Tessera"), at("Gallium")];
    const speedups = [...tessera].filter(([key]) => gallium.has(key)).map(([key, pps]) => pps / gallium.get(key));
    return speedups.length > 0 ? [{ mean: mean(speedups), max: Math.max(...speedups) }] : [];
  });
  return perNf.length > 0 ? { mean: mean(perNf.map((s) => s.mean)), max: Math.max(...perNf.map((s) => s.max)) } : null;
}

// Each workload's throughput of the NF's best expert.
function getBestExperts(measured) {
  const experts = groupBy(
    measured.filter((e) => e.is_expert),
    (e) => `${e.nf} ${e.churn_fpm} ${e.skew}`,
  );
  return [...experts.values()].map((ofWorkload) => ofWorkload.reduce((best, e) => (e.measured.pps > best.measured.pps ? e : best)));
}

function buildTiles(solutions, measured) {
  const tessera = solutions.filter((s) => s.system === "Tessera");
  const sustained = (system) => {
    const ofSystem = system === "Expert" ? getBestExperts(measured) : measured.filter((e) => systemOf(e) === system);
    return ofSystem.length > 0 ? `${ofSystem.filter(isSustained).length} of ${ofSystem.length}` : "–";
  };
  const speedup = getSpeedup(measured);
  const predicted = measured.filter((e) => e.system === "Tessera" && e.measured.pps > 0 && e.tput_pps !== null);
  const errors = predicted.map((e) => Math.abs(e.tput_pps - e.measured.pps) / e.measured.pps);
  const times = tessera.map((s) => s.search_seconds);
  return element(
    "div",
    { class: "tiles" },
    tile(String(solutions.length), "solutions", `${new Set(solutions.map((s) => s.program)).size} distinct P4 programs`),
    tile(sustained("Tessera"), "workloads Tessera sustains", `Gallium ${sustained("Gallium")}, experts ${sustained("Expert")}, in every run`),
    tile(speedup ? `${formatCount(speedup.mean, 0)}×` : "–", "mean speedup over Gallium", speedup ? `at most ${formatCount(speedup.max, 0)}×; no sustained rate counts as 1 Mpps` : ""),
    tile(errors.length > 0 ? formatPercent(median(errors)) : "–", "median prediction error", errors.length > 0 ? `${formatPercent(errors.filter((e) => e <= 0.1).length / errors.length)} of workloads within 10%` : ""),
    tile(times.length > 0 ? `${formatCount(mean(times), 0)} s` : "–", "mean search time", times.length > 0 ? `at most ${formatCount(Math.max(...times), 0)} s` : ""),
  );
}

// A summary's mean and its range, each a table's cell.
const meanAndRange = (entry, format) => (entry ? [format(entry.value), `${format(entry.low)} – ${format(entry.high)}`] : ["–", "–"]);

function buildThroughput(measured, nfs) {
  const best = getBestExperts(measured);
  const rows = nfs.flatMap(({ nf, label }) => {
    const values = {};
    for (const { key } of SYSTEMS) {
      const ofSystem = (key === "Expert" ? best : measured.filter((e) => systemOf(e) === key)).filter((e) => e.nf === nf);
      const summary = summarize(ofSystem.map((e) => e.measured.pps));
      if (summary) {
        values[key] = { ...summary, sustained: ofSystem.filter(isSustained).length };
      }
    }
    return Object.keys(values).length > 0 ? [{ label, values }] : [];
  });
  const table = dataTable(
    "Per NF",
    ["NF", ...SYSTEMS.map((s) => ({ group: s.label, columns: ["Mean (Mpps)", "Range (Mpps)", "Workloads sustained"] }))],
    rows.map((row) => [row.label, ...SYSTEMS.flatMap((s) => [...meanAndRange(row.values[s.key], formatMpps), row.values[s.key] ? `${row.values[s.key].sustained} of ${row.values[s.key].count}` : "–"])]),
  );
  return panel("Measured throughput", legend(SYSTEMS), horizontalBars({ rows, series: SYSTEMS, format: formatMpps }), table);
}

function buildPrediction(measured, onOpen) {
  const points = measured.filter((e) => e.system === "Tessera" && e.tput_pps !== null).map((e) => ({ x: e.tput_pps / 1e6, y: e.measured.pps / 1e6, entry: e }));
  const max = Math.max(100, ...points.flatMap((p) => [p.x, p.y]));
  return panel("Predicted against measured", scatter({ points, max, format: (v) => formatCount(v, 0), onOpen: (point) => onOpen(point.entry), xLabel: "Predicted (Mpps)", yLabel: "Measured (Mpps)" }));
}

function buildStagesByChurn(solutions) {
  const tessera = solutions.filter((s) => s.system === "Tessera" && s.stages !== null);
  const churns = [...new Set(tessera.map((s) => s.churn_fpm))].sort((a, b) => a - b);
  const groups = churns.map((churn) => ({ label: formatChurn(churn), values: tessera.filter((s) => s.churn_fpm === churn).map((s) => 100 * s.stages) }));
  const percent = (v) => `${formatCount(v, 0)}%`;
  const table = dataTable(
    "Tessera, per churn",
    ["Churn (flows per minute)", "Solutions", { group: "Pipeline stages used (% of the switch's)", columns: ["Median", "25th – 75th percentile", "Range"] }],
    groups.map(({ label, values }) => {
      const sorted = [...values].sort((a, b) => a - b);
      const [low, q1, mid, q3, high] = [0, 0.25, 0.5, 0.75, 1].map((q) => quantile(sorted, q));
      return [label, sorted.length, percent(mid), `${percent(q1)} – ${percent(q3)}`, `${percent(low)} – ${percent(high)}`];
    }),
  );
  return panel("Pipeline stages by churn", boxPlot({ groups, max: 100, format: (v) => `${v}%`, xLabel: "Churn (flows per minute)" }), table);
}

function buildDataStructures(solutions) {
  const tessera = solutions.filter((s) => s.system === "Tessera");
  const churns = [...new Set(tessera.map((s) => s.churn_fpm))].sort((a, b) => a - b);
  const names = [...new Set(tessera.flatMap((s) => s.data_structures))];
  const share = (name, churn) => {
    const atChurn = tessera.filter((s) => s.churn_fpm === churn);
    return atChurn.length === 0 ? 0 : atChurn.filter((s) => s.data_structures.includes(name)).length / atChurn.length;
  };
  names.sort((a, b) => churns.reduce((sum, c) => sum + share(b, c), 0) - churns.reduce((sum, c) => sum + share(a, c), 0));
  const cell = (value) => element("td", {}, element("span", { class: `cell b${Math.min(6, Math.floor(value * 7))}` }, value > 0 ? formatCount(100 * value, 0) : ""));
  return panel(
    "Data structures by churn",
    element(
      "table",
      { class: "heatmap share" },
      element(
        "thead",
        {},
        element("tr", {}, element("th", { rowspan: 2, scope: "col" }, "Data structure"), element("th", { colspan: churns.length, class: "spanning" }, "Tessera's solutions that use it (%), per churn (flows per minute)")),
        element("tr", {}, ...churns.map((c) => element("th", { scope: "col" }, formatChurn(c)))),
      ),
      element("tbody", {}, ...names.map((name) => element("tr", {}, element("th", { scope: "row" }, name), ...churns.map((c) => cell(share(name, c)))))),
    ),
  );
}

function getResourceRows(solutions, experts, nfs, metric) {
  return nfs.flatMap(({ nf, label }) => {
    const values = {};
    for (const { key } of SYSTEMS) {
      const ofSystem = (key === "Expert" ? experts : solutions.filter((s) => s.system === key)).filter((s) => s.nf === nf && s[metric] !== null);
      const summary = summarize(ofSystem.map((s) => 100 * s[metric]));
      if (summary) {
        values[key] = summary;
      }
    }
    return Object.keys(values).length > 0 ? [{ label, values }] : [];
  });
}

function buildResources(solutions, experts, nfs, resource) {
  const rows = getResourceRows(solutions, experts, nfs, resource);
  const percent = (v) => `${formatCount(v, 1)}%`;
  const table = dataTable(
    `${RESOURCE_METRICS[resource]} used, per NF (% of the switch's)`,
    ["NF", ...SYSTEMS.map((s) => ({ group: s.label, columns: ["Mean", "Range"] }))],
    rows.map((row) => [row.label, ...SYSTEMS.flatMap((s) => meanAndRange(row.values[s.key], percent))]),
  );
  return panel(`Switch resources: ${RESOURCE_METRICS[resource]}`, legend(SYSTEMS), horizontalBars({ rows, series: SYSTEMS, format: (v) => `${formatCount(v, 0)}%` }), table);
}

function buildSearch(solutions, nfs) {
  const tessera = solutions.filter((s) => s.system === "Tessera");
  const rows = nfs.flatMap(({ nf, label }) => {
    const ofNf = tessera.filter((s) => s.nf === nf);
    return ofNf.length > 0 ? [{ label, solutions: ofNf, values: { time: summarize(ofNf.map((s) => s.search_seconds)) } }] : [];
  });
  const thousands = (v) => formatCount(v / 1000, v < 10000 ? 1 : 0);
  const table = dataTable(
    "Tessera, per NF",
    [
      "NF",
      { group: "Search time (s)", columns: ["Mean", "Range"] },
      { group: "Mean per search", columns: ["BDD size (nodes)", "Steps", "Backtracks", "Throughput speculation mispredictions", "Speculations (thousands)", "Modules speculated (thousands)", "Plans generated"] },
      { group: "Median per search", columns: ["Time per module speculated (µs)", "Time per plan generated (µs)"] },
    ],
    rows.map(({ label, solutions: ofNf, values }) => {
      const m = (key) => mean(ofNf.map((s) => s[key]));
      const md = (key) => median(ofNf.map((s) => s[key]));
      return [
        label,
        ...meanAndRange(values.time, (v) => formatCount(v, 0)),
        formatCount(m("bdd_nodes"), 0),
        formatCount(m("search_steps"), 0),
        formatCount(m("backtracks"), 1),
        formatCount(m("tput_speculation_mispredictions"), 1),
        thousands(m("speculations")),
        thousands(m("components_speculated")),
        formatCount(m("plans_built"), 0),
        formatCount(md("speculation_us"), 0),
        formatCount(md("commit_us"), 0),
      ];
    }),
  );
  return panel("Search time", horizontalBars({ rows, series: [{ key: "time", label: "Search time", colour: "var(--k0)" }], format: (v) => `${formatCount(v, 0)} s` }), table);
}

function buildDesigns(solutions, nfs) {
  const tessera = solutions.filter((s) => s.system === "Tessera");
  const rows = nfs.flatMap(({ nf, label }) => {
    const ofNf = tessera.filter((s) => s.nf === nf);
    if (ofNf.length === 0) {
      return [];
    }
    return [
      {
        label,
        values: {
          programs: { value: new Set(ofNf.map((s) => s.program)).size, count: ofNf.length, structures: new Set(ofNf.map((s) => s.data_structures.join())).size },
          recirculations: summarize(ofNf.map((s) => s.recirculations ?? 0)),
        },
      },
    ];
  });
  const table = dataTable(
    "Tessera, per NF",
    ["NF", "Workloads", "Distinct P4 programs", "Distinct sets of data structures", { group: "Recirculations in the plan", columns: ["Mean", "Range"] }],
    rows.map(({ label, values: { programs, recirculations } }) => [label, programs.count, programs.value, programs.structures, ...meanAndRange(recirculations, (v) => formatCount(v, 1))]),
  );
  return panel(
    "How much the design varies",
    element("h3", {}, "Distinct P4 programs"),
    horizontalBars({ rows: rows.map((r) => ({ label: r.label, values: { programs: r.values.programs } })), series: [{ key: "programs", label: "Programs", colour: "var(--k0)" }], format: (v) => formatCount(v, 0) }),
    element("h3", {}, "Recirculations"),
    horizontalBars({ rows: rows.map((r) => ({ label: r.label, values: { recirculations: r.values.recirculations } })), series: [{ key: "recirculations", label: "Recirculations", colour: "var(--k0)" }], format: (v) => formatCount(v, 0) }),
    table,
  );
}

// The headline numbers, then the charts of one section.
export function buildStatistics({ section, solutions, measured, experts, onOpen }) {
  const nfs = [...new Map([...solutions, ...measured, ...experts].map((e) => [e.nf, { nf: e.nf, label: e.nf_label }])).values()];
  if (nfs.length === 0) {
    return element("p", { class: "notice" }, "Nothing matches these filters.");
  }
  const hasMeasurements = measured.length > 0;
  const built = {
    performance: () => (hasMeasurements ? [buildThroughput(measured, nfs)] : []),
    prediction: () => (hasMeasurements ? [buildPrediction(measured, onOpen)] : []),
    design: () => [buildStagesByChurn(solutions), buildDataStructures(solutions), buildDesigns(solutions, nfs)],
    resources: () => Object.keys(RESOURCE_METRICS).map((resource) => buildResources(solutions, experts, nfs, resource)),
    search: () => [buildSearch(solutions, nfs)],
  }[section]();
  return element(
    "div",
    { class: "statistics" },
    buildTiles(solutions, measured),
    built.length > 0 ? element("div", { class: "panels" }, ...built) : element("p", { class: "notice" }, "There are no measurements to show."),
  );
}
