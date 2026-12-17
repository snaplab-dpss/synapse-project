import { boxPlot, dataTable, horizontalBars, legend, scatter } from "./charts.js";
import { element, formatChurn, formatCount, formatPercent } from "./common.js";

// Below the slowest rate the testbed tries, a solution counts as this fast, as in the paper's comparison.
const FLOOR_PPS = 1e6;
const SYSTEMS = [
  { key: "Tessera", label: "Tessera", colour: "var(--k0)" },
  { key: "Gallium", label: "Gallium", colour: "var(--k1)" },
  { key: "Expert", label: "Expert", colour: "var(--k2)" },
];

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

// The charts call the handler without an event when the pointer leaves: then there is nothing to describe.
function onHover(tooltip, describe) {
  return (event, ...args) => (event ? describe(event, ...args) : tooltip(null));
}

function panel(title, description, ...content) {
  return element("section", { class: "panel" }, element("h2", {}, title), ...(description ? [element("p", { class: "muted" }, description)] : []), ...content);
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

function buildThroughput(measured, nfs, tooltip) {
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
  const show = onHover(tooltip, (event, row, system, entry) =>
    tooltip(event, `${row.label}, ${system.label}`, [
      ["Mean", `${formatMpps(entry.value)} Mpps`],
      ["Range", `${formatMpps(entry.low)} – ${formatMpps(entry.high)} Mpps`],
      ["Sustained in every run", `${entry.sustained} of ${entry.count} workloads`],
    ]));
  return panel(
    "Measured throughput",
    "Mean over the workloads, in Mpps, with the range between the lowest and the highest. For an NF with several expert solutions, each workload counts the fastest.",
    legend(SYSTEMS),
    horizontalBars({ rows, series: SYSTEMS, format: formatMpps, tooltip: show }),
    dataTable(["NF", ...SYSTEMS.map((s) => `${s.label} (Mpps)`)], rows.map((row) => [row.label, ...SYSTEMS.map((s) => (row.values[s.key] ? formatMpps(row.values[s.key].value) : "–"))])),
  );
}

function buildPrediction(measured, tooltip) {
  const points = measured
    .filter((e) => e.system === "Tessera" && e.tput_pps !== null)
    .map((e) => ({ x: e.tput_pps / 1e6, y: e.measured.pps / 1e6, entry: e, href: `#/solution/${encodeURIComponent(e.name)}/overview` }));
  const max = Math.max(100, ...points.flatMap((p) => [p.x, p.y]));
  const show = onHover(tooltip, (event, point) =>
    tooltip(event, `${point.entry.nf_label}, ${formatChurn(point.entry.churn_fpm)} fpm, skew ${point.entry.skew}`, [
      ["Predicted", `${formatCount(point.x, 0)} Mpps`],
      ["Measured", `${formatCount(point.y, 0)} Mpps`],
    ]));
  return panel(
    "Predicted against measured",
    "Each of Tessera's solutions under the workload it was generated for. On the dashed line the prediction is exact; above it the solution was faster than predicted.",
    scatter({ points, max, format: (v) => formatCount(v, 0), tooltip: show, xLabel: "Predicted (Mpps)", yLabel: "Measured (Mpps)" }),
  );
}

function buildStagesByChurn(solutions, tooltip) {
  const tessera = solutions.filter((s) => s.system === "Tessera" && s.stages !== null);
  const churns = [...new Set(tessera.map((s) => s.churn_fpm))].sort((a, b) => a - b);
  const groups = churns.map((churn) => ({ label: formatChurn(churn), values: tessera.filter((s) => s.churn_fpm === churn).map((s) => 100 * s.stages) }));
  const show = onHover(tooltip, (event, group, stats) =>
    tooltip(event, `${group.label} fpm`, [
      ["Solutions", String(stats.count)],
      ["Median", `${formatCount(stats.median, 0)}%`],
      ["Middle half", `${formatCount(stats.q1, 0)} – ${formatCount(stats.q3, 0)}%`],
      ["Range", `${formatCount(stats.low, 0)} – ${formatCount(stats.high, 0)}%`],
    ]));
  return panel("Pipeline stages by churn", "Stages Tessera's solutions use, in %. Boxes span the middle half, lines the median, whiskers the range.", boxPlot({ groups, max: 100, format: (v) => `${v}%`, tooltip: show, xLabel: "Churn (flows per minute)" }));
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
  const cell = (value) => element("td", {}, element("span", { class: `cell b${Math.min(6, Math.floor(value * 7))}`, title: formatPercent(value) }, value === 0 ? "" : formatCount(100 * value, 0)));
  return panel(
    "Data structures by churn",
    "Share of Tessera's solutions using each data structure, in %.",
    element(
      "table",
      { class: "heatmap share" },
      element("thead", {}, element("tr", {}, element("th", {}, ""), ...churns.map((c) => element("th", { scope: "col" }, `${formatChurn(c)} fpm`)))),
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
        values[key] = { ...summary, names: [...new Set(ofSystem.map((s) => s.system))] };
      }
    }
    return Object.keys(values).length > 0 ? [{ label, values }] : [];
  });
}

function buildResources(solutions, experts, nfs, tooltip) {
  const metrics = { all_resources: "Mean of all resources", stages: "Pipeline stages", sram: "SRAM", vliw: "VLIW" };
  const show = onHover(tooltip, (event, row, system, entry) =>
    tooltip(event, `${row.label}, ${system.key === "Expert" ? entry.names.join(" and ") : system.label}`, [
      ["Mean", `${formatCount(entry.value, 1)}%`],
      ...(entry.count > 1 ? [["Range", `${formatCount(entry.low, 1)} – ${formatCount(entry.high, 1)}%`]] : []),
      ["Solutions", String(entry.count)],
    ]));
  const picker = element("div", { class: "options" });
  const chart = element("div", {});
  const draw = (chosen) => {
    tooltip(null);
    picker.replaceChildren(...Object.entries(metrics).map(([key, name]) => element("button", { "aria-pressed": String(key === chosen), onclick: () => draw(key) }, name)));
    chart.replaceChildren(horizontalBars({ rows: getResourceRows(solutions, experts, nfs, chosen), series: SYSTEMS, format: (v) => `${formatCount(v, 0)}%`, tooltip: show }));
  };
  draw("all_resources");
  return panel("Switch resources", "Share of the switch each system's solutions use, in %: the mean over the NF's solutions, with their range. Experts are averaged when an NF has several.", picker, legend(SYSTEMS), chart);
}

function buildSearch(solutions, nfs, tooltip) {
  const tessera = solutions.filter((s) => s.system === "Tessera");
  const rows = nfs.flatMap(({ nf, label }) => {
    const ofNf = tessera.filter((s) => s.nf === nf);
    return ofNf.length > 0 ? [{ label, solutions: ofNf, values: { time: summarize(ofNf.map((s) => s.search_seconds)) } }] : [];
  });
  const show = onHover(tooltip, (event, row, _, entry) =>
    tooltip(event, row.label, [
      ["Mean", `${formatCount(entry.value, 0)} s`],
      ["Range", `${formatCount(entry.low, 0)} – ${formatCount(entry.high, 0)} s`],
      ["Solutions", String(entry.count)],
    ]));
  const thousands = (v) => formatCount(v / 1000, v < 10000 ? 1 : 0);
  const table = element(
    "table",
    { class: "numbers" },
    element("thead", {}, element("tr", {}, ...["NF", "BDD nodes", "Steps", "Backtracks", "Spec. (×10³)", "Components spec. (×10³)", "Plans built", "Spec. (µs)", "Commit (µs)"].map((h) => element("th", {}, h)))),
    element(
      "tbody",
      {},
      ...rows.map(({ label, solutions: ofNf }) => {
        const m = (key) => mean(ofNf.map((s) => s[key]));
        const md = (key) => median(ofNf.map((s) => s[key]));
        return element(
          "tr",
          {},
          ...[label, formatCount(m("bdd_nodes"), 0), formatCount(m("search_steps"), 0), formatCount(m("backtracks"), 1), thousands(m("speculations")), thousands(m("components_speculated")), formatCount(m("plans_built"), 0), formatCount(md("speculation_us"), 0), formatCount(md("commit_us"), 0)].map((v) =>
            element("td", {}, v),
          ),
        );
      }),
    ),
  );
  return panel(
    "Search",
    "How long Tessera took to find its solutions, in seconds, and what its search did: means over the NF's solutions, and medians for the time a speculation and a commit take.",
    horizontalBars({ rows, series: [{ key: "time", label: "Search time", colour: "var(--k0)" }], format: (v) => `${formatCount(v, 0)} s`, tooltip: show }),
    element("div", { class: "table-scroll" }, table),
  );
}

function buildDesigns(solutions, nfs, tooltip) {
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
  const showPrograms = onHover(tooltip, (event, row, _, entry) =>
    tooltip(event, row.label, [
      ["Distinct P4 programs", `${entry.value} for ${entry.count} workloads`],
      ["Distinct sets of data structures", String(entry.structures)],
    ]));
  const showRecirculations = onHover(tooltip, (event, row, _, entry) =>
    tooltip(event, row.label, [
      ["Mean", formatCount(entry.value, 1)],
      ["Range", `${entry.low} – ${entry.high}`],
    ]));
  return panel(
    "How much the design varies",
    "Distinct P4 programs among Tessera's solutions of each NF, and the recirculations in their execution plans: the mean with its range.",
    element("h3", {}, "Distinct P4 programs"),
    horizontalBars({ rows: rows.map((r) => ({ label: r.label, values: { programs: r.values.programs } })), series: [{ key: "programs", label: "Programs", colour: "var(--k0)" }], format: (v) => formatCount(v, 0), tooltip: showPrograms }),
    element("h3", {}, "Recirculations"),
    horizontalBars({ rows: rows.map((r) => ({ label: r.label, values: { recirculations: r.values.recirculations } })), series: [{ key: "recirculations", label: "Recirculations", colour: "var(--k0)" }], format: (v) => formatCount(v, 0), tooltip: showRecirculations }),
  );
}

export function buildStatistics({ solutions, measured, experts, tooltip }) {
  const nfs = [...new Map([...solutions, ...measured, ...experts].map((e) => [e.nf, { nf: e.nf, label: e.nf_label }])).values()];
  if (nfs.length === 0) {
    return element("p", { class: "notice" }, "Nothing matches these filters.");
  }
  const hasMeasurements = measured.length > 0;
  return element(
    "div",
    { class: "statistics" },
    buildTiles(solutions, measured),
    element(
      "div",
      { class: "panels" },
      ...(hasMeasurements ? [buildThroughput(measured, nfs, tooltip), buildPrediction(measured, tooltip)] : []),
      buildStagesByChurn(solutions, tooltip),
      buildDataStructures(solutions),
      buildResources(solutions, experts, nfs, tooltip),
      buildSearch(solutions, nfs, tooltip),
      buildDesigns(solutions, nfs, tooltip),
    ),
  );
}
