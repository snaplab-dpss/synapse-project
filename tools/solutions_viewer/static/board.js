import { element } from "./common.js";

// The control board, on the left of every page, is the only place with controls. These are its parts.

export function group(title, ...children) {
  return element("section", { class: "group" }, element("h2", {}, title), ...children);
}

export function field(label, control) {
  return element("div", { class: "field" }, element("span", { class: "field-label" }, label), control);
}

// options: [{ label, pressed, onclick, disabled }]
export function options(items, className = "options") {
  return element("div", { class: className }, ...items.map(({ label, pressed = false, onclick, disabled = false }) => element("button", { "aria-pressed": String(pressed), onclick, disabled }, label)));
}

// items: [{ label, current, onclick }]
export function viewList(items) {
  return element("ul", { class: "view-list" }, ...items.map(({ label, current, onclick }) => element("li", {}, element("button", { class: "view", "aria-pressed": String(current), onclick }, label))));
}

export function facts(pairs) {
  return element("dl", { class: "facts" }, ...pairs.filter(([, value]) => value !== null && value !== undefined).flatMap(([name, value]) => [element("dt", {}, name), element("dd", {}, String(value))]));
}
