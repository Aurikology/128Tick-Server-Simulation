// The WebAssembly build runs all three worlds and they agree: node tests/wasm.test.mjs _site/tick.wasm
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { SIZES, load, race } from "../docs/site/run.mjs";

const x = await load(await readFile(process.argv[2]));
const seen = new Set();
for (const [name, size] of Object.entries(SIZES)) {
  const r = race(x, size, process.argv[3] === "full" ? {} : { rounds: 1, ticks: 64 });
  console.log(name.padEnd(7), r.entities, Object.entries(r.us).map(([k, v]) => `${k} ${v.toFixed(1)} us`).join("  "), r.checksum);
  assert.ok(r.same, `${name}: the three layouts disagree: ${r.checksum}`);
  assert.equal(r.entities, size.players + size.shots * 96);
  seen.add(r.checksum);
}
assert.equal(seen.size, 3);
assert.ok(!race(x, SIZES.small, { rounds: 1, ticks: 64, seed: 7 }).checksum.includes([...seen][0]), "the seed changes the match");
