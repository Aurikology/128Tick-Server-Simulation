// Runs the three worlds on one machine. Used by the page's worker and by tests/wasm.test.mjs.
export const LAYOUTS = ["heap", "pool", "soa"];
export const SIZES = {  // same workloads as tick_bench; fewer timed ticks where one tick is long
  small: { players: 1000, shots: 100, ticks: 8192 },
  medium: { players: 10000, shots: 1000, ticks: 1024 },
  large: { players: 50000, shots: 5000, ticks: 192 },
};
const WARMUP = 256;

export async function load(bytes) {
  const none = () => 0;
  const { instance } = await WebAssembly.instantiate(bytes, {
    env: { emscripten_notify_memory_growth: none },
    wasi_snapshot_preview1: { fd_close: none, fd_write: none, fd_seek: none, fd_read: none, proc_exit: none },
  });
  instance.exports._initialize?.();
  return instance.exports;
}

// The arms take turns inside each round, as in tick_bench. A browser's clock is too coarse to time
// one tick, so a round's figure is the whole batch divided by its ticks; the result is the median round.
export function race(x, size, { rounds = 3, seed = 128, ticks = size.ticks, progress = () => {} } = {}) {
  const us = { heap: [], pool: [], soa: [] }, sums = new Set();
  let entities = 0;
  for (let r = 0; r < rounds; r++) {
    LAYOUTS.forEach((name, k) => {
      progress((r * 3 + k) / (rounds * 3), name);
      const w = x.tk_create(k, size.players, size.shots, seed);
      x.tk_run(w, WARMUP);
      const t0 = performance.now();
      x.tk_run(w, ticks);
      us[name].push((performance.now() - t0) * 1000 / ticks);
      entities = x.tk_entities(w);
      sums.add(`${entities}:${x.tk_checksum(w)}`);
      x.tk_destroy(w);
    });
  }
  const mid = (v) => [...v].sort((a, b) => a - b)[v.length >> 1];
  return { entities, us: Object.fromEntries(LAYOUTS.map((n) => [n, mid(us[n])])), rounds: us, same: sums.size === 1, checksum: [...sums].join(" ") };
}
