import { columns } from "./charts.js";
import { clear, element, fetchText, formatCount, formatPercent } from "./common.js";
import { facts } from "./board.js";

// What synapse calls a line of its report, and what the page calls it. A line left out keeps synapse's name.
const NAMES = {
  "Input BDD file": "BDD",
  "Targets config": "Targets configuration",
  "Profile file": "Profile",
  Tput: "Throughput",
  Spec: "Speculated throughput",
  "BDD Progress": "BDD nodes placed",
  "Memory Usage": "Memory",
  "Elapsed time": "Search time",
  "Search space size": "Plans in the search space",
  "Unfinished EPs": "Unfinished plans",
  "Finished EPs": "Finished plans",
  "Avg BDD size": "Mean BDD size",
  "Num phase 1 speculations": "Speculations",
  "Num phase 2 speculations": "Nested speculations",
  "Num speculated modules": "Modules speculated",
  "Num EPs generated": "Plans generated",
};
const PIPELINE_HEADING = "Switch placement";
const COLOR_STEPS = 7;

const tidy = (value) => value.replaceAll("'", ",");
const number = (value) => Number(value.replaceAll("'", ""));

// The report is indented "Name: value" lines under unindented headings, then the switch's stages.
function parseReport(text) {
  const sections = new Map();
  const stages = [];
  let section = null;
  let list = null;
  let inPipeline = false;
  for (const line of text.split("\n")) {
    if (line.trim() === "" || /^[=-]+/.test(line)) {
      continue;
    }
    if (line.startsWith(`${PIPELINE_HEADING}:`)) {
      inPipeline = true;
      continue;
    }
    if (inPipeline) {
      const stage = line.match(/^Stage (\d+)/);
      const objects = line.match(/^Objs: \[(.*)\]/);
      const resource = line.match(/^([^:]+): ([\d']+)\/([\d']+)( B)?/);
      if (stage) {
        stages.push({ stage: Number(stage[1]), resources: [], objects: [] });
      } else if (objects) {
        stages.at(-1).objects = objects[1] ? objects[1].split(",") : [];
      } else if (resource) {
        stages.at(-1).resources.push({ name: resource[1], used: number(resource[2]), total: number(resource[3]), unit: resource[4] ? " B" : "" });
      }
      continue;
    }
    const indent = line.match(/^ */)[0].length;
    const [, name, value] = line.trim().match(/^([^:]+?):\s*(.*)$/) ?? [null, line.trim(), ""];
    if (indent === 0) {
      section = [];
      sections.set(name, section);
      list = null;
    } else if (indent === 2 && section) {
      list = value === "" ? [] : null;
      section.push([name, list ?? value]);
    } else if (list) {
      list.push([name, value]);
    }
  }
  return { sections, stages };
}

function describe(name, value) {
  if (name === "No reorder") {
    return ["Reordering", value === "0" ? "allowed" : "not allowed"];
  }
  if (name === "Not greedy") {
    return ["Greedy", value === "0" ? "yes" : "no"];
  }
  if (name === "Targets") {
    return [name, value.map(([target]) => target).join(", ")];
  }
  if (name === "Design space") {
    return ["Design space", value.replace(/^10\^(\d+)$/, (_, power) => `10${String.fromCharCode(...[...power].map((d) => "⁰¹²³⁴⁵⁶⁷⁸⁹".charCodeAt(d)))}`)];
  }
  if (name === "Score") {
    // Its parts are separated by commas, so their thousands by thin spaces.
    return [name, value.replaceAll("'", "\u202f").replaceAll(",", ", ")];
  }
  const shown = tidy(String(value))
    .replace(/\((\d+(?:\.\d+)?)%\)/, (_, percent) => `(${formatCount(Number(percent), 1)}%)`)
    .replace(/(?<![\w.,])\d{5,}(?![\w.,])/g, (digits) => formatCount(Number(digits), 0));
  return [NAMES[name] ?? name, shown];
}

// A wide panel takes a whole row of the page's grid; the others share rows.
function panel(title, ...content) {
  return element("section", { class: "panel" }, element("h2", {}, title), ...content);
}

const widePanel = (title, ...content) => Object.assign(panel(title, ...content), { className: "panel wide" });

function buildFacts(title, lines) {
  return panel(title, facts(lines.filter(([, value]) => !Array.isArray(value) || value.length > 0).filter(([name]) => name !== "Avg children per node").map(([name, value]) => describe(name, value))));
}

function buildImplementations(lines) {
  const rows = lines.map(([object, implementation]) => {
    const [target, kind] = implementation.split("::");
    return element("tr", {}, element("td", { "data-label": "Data structure" }, kind ?? implementation), element("td", { "data-label": "Target" }, target), element("td", { class: "muted", "data-label": "Object address" }, object));
  });
  return panel(
    "Stateful implementations",
    element("table", { class: "numbers" }, element("thead", {}, element("tr", {}, element("th", {}, "Data structure"), element("th", {}, "Target"), element("th", {}, "Object address"))), element("tbody", {}, ...rows)),
  );
}

// One row per stage, one column per resource, each cell the share in use; the stage's tables and registers last.
function buildPipeline(stages) {
  const resources = stages[0].resources.map(({ name, total, unit }) => ({ name, total, unit }));
  const cell = ({ name, used, total }) => {
    const share = total > 0 ? used / total : 0;
    const colour = used === 0 ? "" : `b${Math.min(COLOR_STEPS - 1, Math.floor(share * COLOR_STEPS))}`;
    return element("td", { "data-label": name }, element("span", { class: `cell ${colour}` }, formatPercent(share)));
  };
  return widePanel(
    `${PIPELINE_HEADING}: ${stages.length} ${stages.length === 1 ? "stage" : "stages"}`,
    element(
      "table",
      { class: "pipeline" },
      element(
        "thead",
        {},
        element(
          "tr",
          {},
          element("th", {}, ""),
          ...resources.map(({ name, total, unit }) => element("th", {}, name, element("span", {}, `of ${formatCount(total, 0)}${unit}`))),
          element("th", { class: "objects" }, "Placed"),
        ),
      ),
      element(
        "tbody",
        {},
        ...stages.map(({ stage, resources: used, objects }) =>
          element("tr", {}, element("th", { scope: "row" }, `Stage ${stage}`), ...used.map(cell), element("td", { class: "objects", "data-label": "Placed" }, element("div", { class: "chips" }, ...objects.map((name) => element("span", {}, name))))),
        ),
      ),
    ),
  );
}

function buildBranching(lines) {
  const points = lines.map(([node, average]) => ({ label: node.replace("Node ", ""), value: Number(average) })).sort((a, b) => a.label - b.label);
  return widePanel("Branching per BDD node", columns({ points, format: (v) => formatCount(v, 0), xLabel: "BDD node", yLabel: "Tofino plans offered (mean)" }));
}

export async function openReport(page, solution) {
  clear(page, element("p", { class: "notice" }, "Loading…"));
  const { sections, stages } = parseReport(await fetchText(`api/solutions/${encodeURIComponent(solution.name)}/file/report`));
  const section = (name) => sections.get(name) ?? [];
  const branching = section("Search Metadata").find(([name]) => name === "Avg children per node")?.[1] ?? [];
  clear(
    page,
    element(
      "div",
      { class: "overview" },
      buildFacts("Solution", section("Winner")),
      ...(stages.length > 0 ? [buildPipeline(stages)] : []),
      buildImplementations(section("Stateful Implementations")),
      buildFacts("Search", section("Search Metadata")),
      ...(branching.length > 0 ? [buildBranching(branching)] : []),
      buildFacts("Speculation", section("Global Stats")),
      buildFacts("Run", section("Args")),
    ),
  );
  return () => {};
}
