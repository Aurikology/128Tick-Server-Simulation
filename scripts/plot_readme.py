#!/usr/bin/env python3
"""README chart, parsed from a committed raw benchmark file.

  docs/img/tick-{light,dark}.svg   per-tick time at the large size (530,000 entities) for heap,
                                   pool, SoA with the vectorizer off, and SoA, against the
                                   7.8 ms budget of a 128 Hz tick

Each value is the mean of the two runs in the file (each run is itself the median of 3
rounds). Heap and pool come from the default build; "SoA, no SIMD" from tick_bench_novec.

usage: python scripts/plot_readme.py [--preview DIR]      (needs matplotlib)
"""
import re
import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
RAW = ROOT / "results" / "bench-2026-12-14-vec-split.txt"
OUT = ROOT / "docs" / "img"
BUDGET_US = 1e6 / 128
MODES = {
    "light": dict(ink="#191919", ink2="#666666", grid="#e7e7e7", accent="#257de0", rest="#b8b8b8",
                  warn="#c2410c", bg="#ffffff"),
    "dark": dict(ink="#efefef", ink2="#9c9c9c", grid="#303030", accent="#338ced", rest="#5c5c5c",
                 warn="#fb923c", bg="#0d1117"),
}


def large_rows():
    """{build: [ (heap_med, heap_p99, pool_med, pool_p99, soa_med, soa_p99), ... per run ]}"""
    out = {"vec": [], "novec": []}
    build = None
    for line in RAW.read_text().splitlines():
        if line.startswith("##### tick_bench_novec"):
            build = "novec"
        elif line.startswith("##### tick_bench"):
            build = "vec"
        elif line.startswith("large") and build:
            f = line.split()
            out[build].append(tuple(float(x) for x in f[2:8]))
    assert len(out["vec"]) == 2 and len(out["novec"]) == 2, out
    return out


def mean(xs):
    return sum(xs) / len(xs)


def bars():
    r = large_rows()
    v, n = r["vec"], r["novec"]
    return [  # label, median, p99, highlight
        ("Heap: one new per entity", mean([x[0] for x in v]), mean([x[1] for x in v]), False),
        ("Pool: one packed array", mean([x[2] for x in v]), mean([x[3] for x in v]), False),
        ("SoA, vectorizer off", mean([x[4] for x in n]), mean([x[5] for x in n]), False),
        ("SoA: one array per field", mean([x[4] for x in v]), mean([x[5] for x in v]), True),
    ]


def draw(mode, c, data, preview):
    fig, ax = plt.subplots(figsize=(9, 3.2))
    ax.set_facecolor("none")
    labels = [d[0] for d in data][::-1]
    med = [d[1] / 1000 for d in data][::-1]
    p99 = [d[2] / 1000 for d in data][::-1]
    hi = [d[3] for d in data][::-1]
    ax.barh(labels, med, color=[c["accent"] if h else c["rest"] for h in hi], height=0.6)
    ax.plot(p99, range(len(p99)), "|", markersize=16, markeredgewidth=2.2, color=c["ink"])
    base = data[0][1] / 1000
    for y, (m, p, h) in enumerate(zip(med, p99, hi)):
        txt = f"{m:.2f} ms" + ("" if abs(m - base) < 1e-9 else f"  {base / m:.1f}x")
        ax.text(1.02, y, txt, va="center", fontsize=10, color=c["ink"], clip_on=False,
                transform=ax.get_yaxis_transform(), fontweight="bold" if h else "normal")
    ax.text(1.02, len(med) - 0.45, "median", color=c["ink2"], fontsize=9, va="bottom",
            transform=ax.get_yaxis_transform())
    b = BUDGET_US / 1000
    ax.axvline(b, color=c["warn"], linewidth=1.6, linestyle=(0, (4, 3)))
    ax.text(b - 0.08, len(med) - 0.45, "7.8 ms tick budget (128 Hz)", color=c["warn"], fontsize=9,
            ha="right", va="bottom")
    ax.set_xlim(0, b * 1.05)
    ax.set_ylim(-0.6, len(med) - 0.1)
    ax.set_xlabel("time per tick (ms): bar = median, | = p99", color=c["ink2"], fontsize=10)
    for s in ("top", "right", "left"):
        ax.spines[s].set_visible(False)
    ax.spines["bottom"].set_color(c["grid"])
    ax.tick_params(colors=c["ink2"], length=0, labelsize=10)
    for t, h in zip(ax.get_yticklabels(), hi):
        t.set_color(c["ink"])
        if h:
            t.set_fontweight("bold")
    ax.xaxis.grid(True, color=c["grid"], linewidth=0.8)
    ax.set_axisbelow(True)
    fig.suptitle(f"530,000 entities, same work, same checksum: {base / med[0]:.1f}x less time per tick",
                 x=0.01, ha="left", color=c["ink"], fontsize=12, fontweight="bold")
    fig.text(0.01, 0.865, "i5-14450HX, GCC 13.3 -O3, AC power; mean of two runs, each the median "
             "of 3 rounds x 3,840 ticks", color=c["ink2"], fontsize=9)
    fig.tight_layout(rect=(0, 0, 1, 0.86))
    kw = dict(bbox_inches="tight", pad_inches=0.1)
    fig.savefig(OUT / f"tick-{mode}.svg", transparent=True, **kw)
    if preview:
        fig.savefig(Path(preview) / f"tick-{mode}.png", dpi=110, facecolor=c["bg"], **kw)
    plt.close(fig)


def main():
    preview = sys.argv[sys.argv.index("--preview") + 1] if "--preview" in sys.argv else None
    OUT.mkdir(parents=True, exist_ok=True)
    plt.rcParams["svg.fonttype"] = "path"  # text as outlines: same look on every viewer's OS
    plt.rcParams["font.family"] = "DejaVu Sans"
    data = bars()
    for mode, c in MODES.items():
        draw(mode, c, data, preview)
    for d in data:
        print(d)


if __name__ == "__main__":
    main()
