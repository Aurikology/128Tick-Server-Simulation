import { SIZES, load, race } from "./run.mjs";

const core = fetch("tick.wasm").then((r) => {
  if (!r.ok) throw new Error(`tick.wasm: ${r.status}`);
  return r.arrayBuffer();
}).then(load);

onmessage = async ({ data }) => {
  try {
    const x = await core;
    postMessage({ done: race(x, SIZES[data.size], { seed: data.seed, progress: (p, name) => postMessage({ p, name }) }) });
  } catch (e) {
    postMessage({ error: String(e?.message || e) });
  }
};
