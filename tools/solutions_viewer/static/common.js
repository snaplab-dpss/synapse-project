export function element(tag, attributes = {}, ...children) {
  const created = document.createElement(tag);
  for (const [name, value] of Object.entries(attributes)) {
    if (name.startsWith("on")) {
      created.addEventListener(name.slice(2), value);
    } else if (typeof value === "boolean") {
      created.toggleAttribute(name, value);
    } else {
      created.setAttribute(name, value);
    }
  }
  created.append(...children);
  return created;
}

export function clear(parent, ...children) {
  parent.replaceChildren(...children);
}

export function showError(parent, message) {
  clear(parent, element("div", { class: "error", role: "alert" }, message));
}

async function fetchOk(url) {
  const response = await fetch(url);
  if (!response.ok) {
    const { error } = await response.json().catch(() => ({ error: response.statusText }));
    throw new Error(error);
  }
  return response;
}

export const fetchJson = async (url) => (await fetchOk(url)).json();
export const fetchText = async (url) => (await fetchOk(url)).text();

// The text at url, reporting each part received.
export async function fetchTextWithProgress(url, onProgress) {
  const reader = (await fetchOk(url)).body.getReader();
  const parts = [];
  let received = 0;
  for (let read = await reader.read(); !read.done; read = await reader.read()) {
    parts.push(read.value);
    received += read.value.length;
    onProgress(received);
  }
  return new Blob(parts).text();
}

// Where the solutions' files are, from the index.
const files = { directory: "", suffixes: {} };

export function setFiles(directory, suffixes) {
  Object.assign(files, { directory, suffixes });
}

export const getFileUrl = (solution, kind) => `${files.directory}/${encodeURIComponent(solution.name)}${files.suffixes[kind]}`;

// Opens text in a new tab as plain text: a static host may serve a file whose type it doesn't know as a download.
export async function openAsText(getText) {
  const tab = window.open("", "_blank");
  if (!tab) {
    return;
  }
  try {
    tab.location.href = URL.createObjectURL(new Blob([await getText()], { type: "text/plain; charset=utf-8" }));
  } catch (error) {
    tab.close();
    throw error;
  }
}

export function download(text, type, name) {
  const link = element("a", { href: URL.createObjectURL(new Blob([text], { type })), download: name });
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href));
}

// Resolves once the browser has painted, so that a message is on screen before work that holds up the page.
export const afterPaint = () => new Promise((resolve) => requestAnimationFrame(() => setTimeout(resolve)));

export function formatBytes(bytes) {
  return bytes >= 1e6 ? `${formatCount(bytes / 1e6, 1)} MB` : `${formatCount(Math.ceil(bytes / 1e3), 0)} kB`;
}

export function formatCount(value, decimals) {
  return value.toLocaleString("en-US", { maximumFractionDigits: decimals });
}

export function formatPercent(value) {
  return `${formatCount(100 * value, 1)}%`;
}

export function formatChurn(fpm) {
  return fpm >= 1e6 ? `${fpm / 1e6}M` : fpm >= 1e3 ? `${fpm / 1e3}K` : String(fpm);
}

export function formatRate(pps) {
  const [unit, scale] = pps >= 1e9 ? ["Gpps", 1e9] : pps >= 1e6 ? ["Mpps", 1e6] : pps >= 1e3 ? ["Kpps", 1e3] : ["pps", 1];
  return `${formatCount(pps / scale, 2)} ${unit}`;
}

// Steps through a list of matches, around its ends.
export class Cursor {
  constructor(onMove) {
    this.items = [];
    this.position = -1;
    this.onMove = onMove;
  }

  reset(items) {
    this.items = items;
    this.position = -1;
  }

  move(by) {
    if (this.items.length > 0) {
      const from = this.position < 0 && by < 0 ? 0 : this.position;
      this.moveTo((from + by + this.items.length) % this.items.length);
    }
  }

  moveTo(position) {
    this.position = position;
    this.onMove(this.items[position], position);
  }
}

// Enter and Shift+Enter step through the matches; `/` and Ctrl+F reach the box. Returns how to undo the last.
export function bindFinder(input, cursor) {
  input.addEventListener("keydown", (event) => {
    if (event.key === "Enter") {
      cursor.move(event.shiftKey ? -1 : 1);
    } else if (event.key === "Escape") {
      input.value = "";
      input.dispatchEvent(new Event("input"));
      input.blur();
    }
  });
  const focus = (event) => {
    const isTyping = /^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement?.tagName);
    if ((event.key === "/" && !isTyping) || (event.key === "f" && (event.ctrlKey || event.metaKey))) {
      event.preventDefault();
      input.focus();
      input.select();
    }
  };
  addEventListener("keydown", focus);
  return () => removeEventListener("keydown", focus);
}
