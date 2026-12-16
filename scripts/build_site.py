#!/usr/bin/env python3
"""Puts the demo page together: docs/site with the native numbers filled in from the results file.

usage: python scripts/build_site.py [OUT_DIR]   (default _site; run scripts/build-wasm.sh first)
"""
import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RAW = ROOT / "results" / "bench-2026-12-14-vec-split.txt"


def native():
    """Median us per tick at the large size: the mean of the default build's two runs."""
    rows, default = [], False
    for line in RAW.read_text(encoding="utf-8").splitlines():
        if line.startswith("#####"):
            default = "tick_bench (default build" in line
        elif line.startswith("large") and default:
            f = line.split()
            rows.append([float(f[i]) for i in (2, 4, 6)])
    assert len(rows) == 2, rows
    heap, pool, soa = (sum(c) / len(c) for c in zip(*rows))
    return dict(heap=heap, pool=pool, soa=soa)


out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "_site"
out.mkdir(parents=True, exist_ok=True)
us = native()
page = (ROOT / "docs" / "site" / "index.html").read_text(encoding="utf-8")
assert page.count("__DATA__") == 1
claim = f"{us['heap'] / us['soa']:.1f}x faster"
assert page.count(claim) == 2, f"the page's title and heading should both say {claim}"
(out / "index.html").write_text(page.replace("__DATA__", json.dumps(us)), encoding="utf-8", newline="\n")
for name in ("worker.js", "run.mjs"):
    shutil.copy(ROOT / "docs" / "site" / name, out / name)
assert (out / "tick.wasm").exists(), "run scripts/build-wasm.sh first"
print(f"{out}: native {us}")
