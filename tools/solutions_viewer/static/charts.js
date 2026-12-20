import { element } from "./common.js";

const SVG = "http://www.w3.org/2000/svg";
const FONT = 12;
const LABEL_GAP = 8;
const HIT_MARGIN = 4;

export function svg(tag, attributes = {}, ...children) {
  const created = document.createElementNS(SVG, tag);
  for (const [name, value] of Object.entries(attributes)) {
    if (name.startsWith("on")) {
      created.addEventListener(name.slice(2), value);
    } else {
      created.setAttribute(name, value);
    }
  }
  created.append(...children);
  return created;
}

function text(x, y, content, attributes = {}) {
  return svg("text", { x, y, "font-size": FONT, fill: "var(--muted)", ...attributes }, content);
}

// Round steps: the axis ends at the first multiple of a step from 1, 2, 2.5, or 5 times a power of ten that gives at most six intervals.
function niceScale(value) {
  if (value <= 0) {
    return { max: 1, step: 0.25 };
  }
  const power = 10 ** Math.floor(Math.log10(value / 6));
  const step = [1, 2, 2.5, 5, 10].map((s) => s * power).find((s) => Math.ceil(value / s) <= 6);
  return { max: Math.ceil(value / step) * step, step };
}

function ticks({ max, step }) {
  return Array.from({ length: Math.round(max / step) + 1 }, (_, i) => i * step);
}

// One row per group, a thin bar per series. series: [{ key, label, colour }]; rows: [{ label, values: {key: {value, low, high, note}} }]
export function horizontalBars({ rows, series, format, max: fixedMax }) {
  const rowHeight = series.length * 9 + 14;
  const labelWidth = 44;
  const width = 520;
  const plot = width - labelWidth - 64;
  const values = rows.flatMap((row) => Object.values(row.values).flatMap((v) => [v.value, v.high ?? v.value]));
  const scale = niceScale(fixedMax ?? Math.max(0, ...values.filter((v) => v !== null && v !== undefined)));
  const { max } = scale;
  const height = rows.length * rowHeight + 24;
  const x = (value) => labelWidth + (Math.max(0, value) / max) * plot;
  const children = ticks(scale).map((tick) => [
    svg("line", { x1: x(tick), x2: x(tick), y1: 0, y2: height - 20, stroke: "var(--line)", "stroke-width": tick === 0 ? 1.5 : 1 }),
    text(x(tick), height - 4, format(tick), { "text-anchor": "middle" }),
  ]);
  rows.forEach((row, i) => {
    const top = i * rowHeight + 6;
    children.push(text(labelWidth - LABEL_GAP, top + rowHeight / 2, row.label, { "text-anchor": "end", "dominant-baseline": "middle", fill: "var(--text)" }));
    series.forEach((s, j) => {
      const entry = row.values[s.key];
      if (!entry || entry.value === null || entry.value === undefined) {
        return;
      }
      const y = top + j * 9;
      const end = Math.max(x(entry.value), labelWidth + 2);
      const bar = svg("path", { d: `M${labelWidth},${y} h${end - labelWidth - 3} a3,3 0 0 1 3,3 v1 a3,3 0 0 1 -3,3 h${-(end - labelWidth - 3)} z`, fill: s.colour });
      const parts = [bar];
      if (entry.low !== undefined && entry.high !== undefined && entry.high > entry.low) {
        parts.push(svg("line", { x1: x(entry.low), x2: x(entry.high), y1: y + 3.5, y2: y + 3.5, stroke: "var(--text)", "stroke-width": 1.5, opacity: 0.6 }));
      }
      children.push(svg("g", {}, ...parts));
    });
  });
  return svg("svg", { viewBox: `0 0 ${width} ${height}`, class: "chart", role: "img" }, ...children.flat());
}

export function legend(series) {
  return element("div", { class: "chart-legend" }, ...series.map((s) => element("span", {}, element("i", { style: `background: ${s.colour}` }), s.label)));
}

// Points of one series on linear axes from 0, with the line where both are equal. A click on a point opens it.
export function scatter({ points, max: largest, format, onOpen, xLabel, yLabel }) {
  const scale = niceScale(largest);
  const { max } = scale;
  const width = 520;
  const height = 360;
  const left = 66;
  const bottom = 40;
  const plotWidth = width - left - 12;
  const plotHeight = height - bottom - 10;
  const x = (value) => left + (value / max) * plotWidth;
  const y = (value) => 10 + plotHeight - (value / max) * plotHeight;
  const children = ticks(scale).flatMap((tick) => [
    svg("line", { x1: left, x2: left + plotWidth, y1: y(tick), y2: y(tick), stroke: "var(--line)" }),
    text(left - 6, y(tick), format(tick), { "text-anchor": "end", "dominant-baseline": "middle" }),
    text(x(tick), height - bottom + 16, format(tick), { "text-anchor": "middle" }),
  ]);
  children.push(svg("line", { x1: x(0), y1: y(0), x2: x(max), y2: y(max), stroke: "var(--muted)", "stroke-dasharray": "4 4" }));
  children.push(text(left + plotWidth / 2, height - 6, xLabel, { "text-anchor": "middle", fill: "var(--text)" }));
  children.push(text(14, 10 + plotHeight / 2, yLabel, { "text-anchor": "middle", fill: "var(--text)", transform: `rotate(-90 14 ${10 + plotHeight / 2})` }));
  for (const point of points) {
    const [cx, cy] = [x(Math.min(point.x, max)), y(Math.min(point.y, max))];
    const dot = svg(
      "g",
      { tabindex: 0, class: "point", role: "link" },
      svg("circle", { cx, cy, r: 4, fill: "var(--k0)", stroke: "var(--surface)", "stroke-width": 1.5 }),
      svg("circle", { cx, cy, r: 4 + HIT_MARGIN, fill: "transparent" }),
    );
    dot.addEventListener("click", () => onOpen(point));
    dot.addEventListener("keydown", (event) => event.key === "Enter" && onOpen(point));
    children.push(dot);
  }
  return svg("svg", { viewBox: `0 0 ${width} ${height}`, class: "chart", role: "img" }, ...children);
}

// One column per point, in the order given, on a linear axis from 0. points: [{ label, value }]
export function columns({ points, format, xLabel, yLabel }) {
  const width = 760;
  const height = 240;
  const left = 56;
  const bottom = 44;
  const top = 10;
  const plotWidth = width - left - 8;
  const plotHeight = height - bottom - top;
  const scale = niceScale(Math.max(0, ...points.map((p) => p.value)));
  const band = plotWidth / Math.max(points.length, 1);
  const barWidth = Math.max(1, Math.min(16, band - 2));
  const y = (value) => top + plotHeight - (value / scale.max) * plotHeight;
  const labelEvery = Math.ceil(points.length / (plotWidth / 26));
  const children = ticks(scale).flatMap((tick) => [
    svg("line", { x1: left, x2: left + plotWidth, y1: y(tick), y2: y(tick), stroke: "var(--line)", "stroke-width": tick === 0 ? 1.5 : 1 }),
    text(left - 6, y(tick), format(tick), { "text-anchor": "end", "dominant-baseline": "middle" }),
  ]);
  points.forEach((point, i) => {
    const center = left + i * band + band / 2;
    if (point.value > 0) {
      const height = y(0) - y(point.value);
      children.push(svg("rect", { x: center - barWidth / 2, y: y(point.value), width: barWidth, height, rx: Math.min(2, height / 2), fill: "var(--k0)" }));
    }
    if (i % labelEvery === 0) {
      children.push(text(center, top + plotHeight + 16, point.label, { "text-anchor": "middle" }));
    }
  });
  children.push(text(left + plotWidth / 2, height - 6, xLabel, { "text-anchor": "middle", fill: "var(--text)" }));
  children.push(text(14, top + plotHeight / 2, yLabel, { "text-anchor": "middle", fill: "var(--text)", transform: `rotate(-90 14 ${top + plotHeight / 2})` }));
  return svg("svg", { viewBox: `0 0 ${width} ${height}`, class: "chart wide", role: "img" }, ...children);
}

export function quantile(sorted, q) {
  const position = (sorted.length - 1) * q;
  const below = Math.floor(position);
  return sorted[below] + (sorted[Math.min(below + 1, sorted.length - 1)] - sorted[below]) * (position - below);
}

// groups: [{ label, values: [number] }]
export function boxPlot({ groups, max: largest, format, xLabel }) {
  const scale = niceScale(largest);
  const { max } = scale;
  const width = 520;
  const height = 230;
  const left = 46;
  const bottom = 40;
  const plotWidth = width - left - 12;
  const plotHeight = height - bottom - 10;
  const y = (value) => 10 + plotHeight - (value / max) * plotHeight;
  const band = plotWidth / groups.length;
  const children = ticks(scale).flatMap((tick) => [svg("line", { x1: left, x2: left + plotWidth, y1: y(tick), y2: y(tick), stroke: "var(--line)" }), text(left - 6, y(tick), format(tick), { "text-anchor": "end", "dominant-baseline": "middle" })]);
  groups.forEach((group, i) => {
    const sorted = [...group.values].sort((a, b) => a - b);
    const centre = left + band * (i + 0.5);
    children.push(text(centre, height - bottom + 16, group.label, { "text-anchor": "middle" }));
    if (sorted.length === 0) {
      return;
    }
    const [low, q1, median, q3, high] = [0, 0.25, 0.5, 0.75, 1].map((q) => quantile(sorted, q));
    const half = Math.min(28, band * 0.3);
    const box = svg(
      "g",
      {},
      svg("line", { x1: centre, x2: centre, y1: y(low), y2: y(high), stroke: "var(--text)", opacity: 0.6 }),
      svg("rect", { x: centre - half, y: y(q3), width: 2 * half, height: Math.max(2, y(q1) - y(q3)), rx: 3, fill: "var(--r3)" }),
      svg("line", { x1: centre - half, x2: centre + half, y1: y(median), y2: y(median), stroke: "var(--text)", "stroke-width": 2 }),
    );
    children.push(box);
  });
  children.push(text(left + plotWidth / 2, height - 6, xLabel, { "text-anchor": "middle", fill: "var(--text)" }));
  return svg("svg", { viewBox: `0 0 ${width} ${height}`, class: "chart", role: "img" }, ...children);
}

// A table under its subtitle. A column is a name, or a group: { group, columns }, whose name spans its columns'.
export function dataTable(caption, columns, rows) {
  const hasGroups = columns.some((c) => typeof c !== "string");
  const groups = columns.map((c) => (typeof c === "string" ? { group: null, columns: [c] } : c));
  const labels = groups.flatMap(({ group, columns: names }) => names.map((name) => (group ? `${group}: ${name}` : name)));
  const groupRow = groups.map(({ group, columns: names }) => (group ? element("th", { colspan: names.length, class: "spanning" }, group) : element("th", { rowspan: 2 }, names[0])));
  const nameRow = groups.flatMap(({ group, columns: names }) => (group ? names.map((name) => element("th", {}, name)) : []));
  const head = hasGroups ? [element("tr", {}, ...groupRow), element("tr", {}, ...nameRow)] : [element("tr", {}, ...labels.map((name) => element("th", {}, name)))];
  const table = element("table", { class: "numbers" }, element("thead", {}, ...head), element("tbody", {}, ...rows.map((row) => element("tr", {}, ...row.map((cell, i) => element("td", { "data-label": labels[i] }, String(cell)))))));
  const wrapper = element("div", { class: "table-block" }, element("h3", {}, caption), table);
  // A table wider than its section turns each row into a card, rather than make the page scroll sideways.
  new ResizeObserver(() => {
    wrapper.classList.remove("cards");
    wrapper.classList.toggle("cards", table.scrollWidth > wrapper.clientWidth);
  }).observe(wrapper);
  return wrapper;
}
