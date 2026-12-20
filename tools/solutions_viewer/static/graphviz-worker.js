// Draws graphs with Graphviz away from the page, which stays responsive meanwhile.
import { instance } from "./vendor/viz.js";

const viz = instance();

onmessage = async ({ data: dot }) => {
  try {
    postMessage({ svg: (await viz).renderString(dot, { format: "svg" }) });
  } catch (error) {
    postMessage({ error: error.message });
  }
};
