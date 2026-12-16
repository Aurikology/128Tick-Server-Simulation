# 128Tick Server Simulation

[![ci](https://github.com/Aurikology/128Tick-Server-Simulation/actions/workflows/ci.yml/badge.svg)](https://github.com/Aurikology/128Tick-Server-Simulation/actions/workflows/ci.yml)

A benchmark of one question that matters for game servers: at 128 ticks per second (7.8 ms per tick), how much does it cost to give every entity its own heap allocation, compared with keeping them all in one pre-allocated pool?

The same simulated match runs in three memory layouts. Players move every tick, and they fire projectiles that fly for 0.75 s and then expire, so entities are created and destroyed for the whole match. Each tick is timed on its own, so the numbers are per-tick latency.

| Layout | How entities are stored |
|---|---|
| `HeapWorld` | One `new` per entity, tracked by a `std::vector<Entity*>`, `delete` on expiry. The usual first prototype. |
| `PoolWorld` | One `SlotMap<Entity>` sized at startup: live entities packed in one array, no allocation during the match. |
| `SoaWorld` | Structure of arrays: one array per field (`px`, `vx`, ...), sized at startup. Loops read only the fields they use, and the float loops vectorize. |

All three worlds draw from the same deterministic random sequence and must end with a bit-identical checksum. This proves they did exactly the same work, and the benchmark fails if they don't.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/tick-dark.svg">
  <img alt="Per-tick time at 530,000 entities against the 7.8 ms budget: heap 4.27 ms median, pool 3.30 ms, structure of arrays with the vectorizer off 1.54 ms, structure of arrays 1.10 ms (3.9x the heap), all with the same checksum." src="docs/img/tick-light.svg" width="100%">
</picture>

**[Race the three layouts in your browser](https://aurikology.github.io/128Tick-Server-Simulation/)**: the same C++, compiled to WebAssembly.

Drawn by `scripts/plot_readme.py` from [the raw output](results/bench-2026-12-14-vec-split.txt) analysed below.

## Results

`tick_bench --rounds 3`, 30 s of match time per round (3,840 ticks after 256 warm-up ticks). Each figure is the median of the 3 rounds, and the three arms run back to back inside each round. Two full runs on AC power, given as a range. Intel i5-14450HX (20 MB L3), GCC 13.3, `-O3`, WSL2 Ubuntu 24.04, 2026-12-14 ([raw output](results/bench-2026-12-14-vec-split.txt)).

| Size | Entities | Heap: median / p99 per tick | Pool: median / p99 | SoA: median / p99 | Pool vs heap | SoA vs pool | Ticks over 7.8 ms (heap / pool / SoA) |
|---|---|---|---|---|---|---|---|
| small: 1,000 players | 10,600 | 22.0-22.4 / 43-62 µs | 21.2-21.3 / 43-60 µs | 13.2-14.1 / 28-37 µs | 1.03-1.06x | 1.50-1.61x | 0 / 0 / 0 |
| medium: 10,000 players | 106,000 | 368-369 / 810-902 µs | 284-291 / 629-719 µs | 168-170 / 334-431 µs | 1.26-1.30x | 1.69-1.71x | 0 / 0 / 0 |
| large: 50,000 players | 530,000 | 4,177-4,371 / 6,901-7,356 µs | 3,279-3,319 / 5,705-5,944 µs | 1,097-1,099 / 2,413-2,483 µs | 1.26-1.33x | 2.98-3.02x | 18 / 1-5 / 0 |

**What this shows.**
- At 10k entities (680 KB) everything fits in cache, and pool vs heap barely matters.
- Once the entities outgrow the caches (530k × 64 B = 34 MB, against a 20 MB L3), the pool is about 1.3x faster than the heap at the median and at p99.
- Splitting the fields apart (SoA) is worth another 1.5-3x on top of the pool, and the gain grows with size. At the large size SoA never missed the 7.8 ms budget; the heap missed it on 18 of 3,840 ticks.

**What it does not show.**
- The pool gain is smaller than "pools are 10x faster" folklore. glibc's allocator hands freed 64-byte chunks back in LIFO order, so heap entities in a single-purpose process stay fairly close together.
- Each tick also does real work: an input per player, position integration and a random draw per entity. Memory is only part of the cost.
- The heap arm has the allocator to itself here, which flatters it. With other allocations going on, as in a real server, the pool's lead grows to 1.3-2.1x with glibc, and to 1.1-1.4x with jemalloc: see [the next section](#a-busy-allocator-packets-in-the-same-heap).
- These numbers come from one laptop under WSL2. CI runs the benchmark only as a smoke test, because shared runners are too noisy to quote. Earlier runs, including one on battery: [2026-12-08](results/bench-2026-12-08.txt), [2026-12-10](results/bench-2026-12-10-soa.txt).

## A busy allocator: packets in the same heap

A real server also allocates packets and strings all the time, and they leave holes in the heap that new entities land in. `--packets 1` models that: 4 buffers per player stay live (32-543 bytes), and between ticks one per player is freed and replaced at random. All three arms get the same traffic from the same seed, outside the timed region, so a tick pays for where its entities ended up and not for the packets' own `malloc`.

Quiet and busy runs alternated, two of each, pinned to one core, 1,920 ticks x 3 rounds ([raw output](results/bench-2026-12-15-busy.txt)). Medians per tick:

| Size | Heap: quiet → busy | Pool: quiet → busy | SoA: quiet → busy | Pool vs heap, quiet | Pool vs heap, busy |
|---|---|---|---|---|---|
| small: 10,600 entities | 21.8-23.9 → 29.0-30.0 µs | 20.2-23.6 → 19.8-23.2 µs | 12.6-13.8 → 13.9-14.0 µs | 1.02-1.08x | **1.30-1.46x** |
| medium: 106,000 | 361-375 → 698-751 µs | 287-291 → 341-360 µs | 168 → 184-195 µs | 1.26-1.29x | **2.05-2.09x** |
| large: 530,000 | 3,879-4,144 → 5,625-5,902 µs | 3,060-3,212 → 3,428-3,628 µs | 1,019-1,112 → 1,484-1,545 µs | 1.27-1.29x | **1.63-1.64x** |

**What this shows.** Traffic elsewhere in the process makes the heap version 1.3-2x slower, without a line of the simulation changing. At the large size the heap arm's p99 goes from 6.0-6.2 ms to 8.7-9.2 ms, past the 7.8 ms budget: it missed 85-157 of the last round's 1,920 ticks, and the pool missed 0-2. The benchmark also reports how many projectiles sit more than 4 KB from the one updated before them; that share rises at every size (13 to 94%, 25 to 47%, 25 to 35%).

**What it does not show.** The traffic also pushes entity data out of the cache before each tick, which is why the pool (up to 1.2x) and SoA (up to 1.5x) slow down too. Comparing the arms under the same traffic cancels most of that, not all. The packet rate, sizes and lifetimes are a plausible model, not a trace from a real server, and this is glibc's allocator only; the next section swaps it.

### Would a better allocator do?

Partly. The same binary with jemalloc 5.3.0 or mimalloc 2.1.2 swapped in through `LD_PRELOAD`, three alternated runs each ([raw output](results/bench-2026-12-15-allocators.txt)). Pool vs heap per tick, lowest to highest of the three runs:

| Size | glibc: quiet / busy | jemalloc: quiet / busy | mimalloc: quiet / busy |
|---|---|---|---|
| small: 10,600 entities | 1.03-1.46x / 1.39-1.45x | 1.12-1.13x / **1.06-1.17x** | 0.96-1.15x / 1.12-1.33x |
| medium: 106,000 | 1.24-1.33x / 1.94-2.01x | 1.11-1.25x / **1.30-1.39x** | 0.99-1.08x / 1.28-1.66x |
| large: 530,000 | 1.28-1.33x / 1.63-1.68x | 1.11-1.19x / **1.31-1.32x** | 1.08-1.15x / 1.66-1.78x |

**What this shows.** A good part of the pool's lead is glibc's doing. With jemalloc, the busy-server lead at the large size falls from about 1.65x to 1.3x, with no code changed. The rest stays: no allocator here beat the pool under traffic at any size. mimalloc is the best of the three when quiet, but at the large size under traffic it scatters projectiles the most (81%, against 35% for glibc and 16% for jemalloc) and gains nothing over glibc.

**What it does not show.** Times from these runs should not be compared across allocators. The laptop slowed down partway through, and even the pool arm, which does not allocate during the match, became up to 1.6x slower at the large size. The ratios hold because the arms run back to back within each round. Both allocators ran with default settings, on one thread, which is not where they are strongest.

## Where the SoA gain comes from: layout vs SIMD

`SoaWorld` stores each field in its own array (`px`, `vx`, ...) and splits a tick into passes. The random draws stay one serial pass in player order; steering and position integration become flat loops over `float` arrays. That changes two things at once: which bytes each loop streams (integration reads 24 bytes per entity instead of a whole 64-byte line), and whether the loops can use SIMD.

To separate them, the build also produces `tick_bench_novec`: the same source compiled with `-fno-tree-vectorize`. GCC's `-fopt-info-vec-optimized` reports 18 vectorized loops in the normal build and 0 in this one. Same two runs as above:

| Size | SoA vs pool, vectorizer off (layout alone) | SoA, vectorizer on vs off (SIMD) | SoA vs pool, both |
|---|---|---|---|
| small: 10,600 entities | 1.04-1.05x | 1.55-1.63x | 1.50-1.61x |
| medium: 106,000 | 1.24-1.27x | 1.43-1.44x | 1.69-1.71x |
| large: 530,000 | 2.28-2.43x | 1.38-1.43x | 2.98-3.02x |

**What this shows.** The answer depends on whether the data fits in cache. At the small size, layout alone buys nothing (1.05x) and the whole SoA gain is SIMD. At the large size it flips: streaming 24 bytes instead of 64 per entity is worth 2.3-2.4x on its own, and SIMD multiplies a further 1.4x on top. The SIMD factor shrinks as the working set grows, because wider arithmetic helps less once the loop is waiting on memory.

**What it does not show.** `-fno-tree-vectorize` applies to the whole binary, so the heap and pool arms change a little too (the heap arm is up to 1.25x slower at the small size without it; the pool arm moves by 1-12%). The SIMD column compares the SoA arm with itself, so it is not affected by that. These are GCC's auto-vectorized 16-byte SSE loops, not hand-written intrinsics.

### Wider SIMD: AVX2

If the large size is memory-bound, wider vectors should help mostly while the data fits in cache. `tick_bench_avx2` is the same source built with `-mavx2 -mno-fma` (32-byte vectors, and no fused multiply-add, so the floats stay the same). GCC vectorizes 34 loops instead of 18. Two runs alternating with the default build, same machine and power ([raw output](results/bench-2026-12-14-avx2.txt)):

| Size | SoA median, SSE2 | SoA median, AVX2 | AVX2 gain |
|---|---|---|---|
| small: 10,600 entities | 13.9 µs | 12.1-13.0 µs | 1.07-1.15x |
| medium: 106,000 | 167.7-173.6 µs | 162.3-165.0 µs | 1.03-1.05x |
| large: 530,000 | 1,033-1,036 µs | 984-989 µs | 1.05x |

**What this shows.** Doubling the vector width is worth only 3-15%. It helps most at the small size, where the loops are compute-bound, and adds little once the working set spills out of cache. That is what the layout-vs-SIMD split predicted: past the caches, the bytes streamed matter more than the arithmetic width. The real 2-3x came from the layout.

**Why the pool got slower.** At the small size the pool arm loses time in the AVX2 build (20.3-20.5 to 23.8-24.2 µs). The cause is one compiler decision in the players loop. The default build updates x, y and z in one pass. With `-mavx2`, GCC 13 splits the loop in two ([loop distribution](https://gcc.gnu.org/onlinedocs/gcc/Optimize-Options.html)): x and y first, then a second pass over the same 64-byte structs just for z. It vectorizes that second pass by picking one float out of each struct with `vpermd` shuffles. Turning off only that split brings the time back (medians of 7 alternating runs, pinned to one core, [raw output](results/pool-avx2-2026-12-15.txt)):

| Pool arm | Players loop alone (1,000 players) | Full tick (10,600 entities) |
|---|---|---|
| SSE2 (default) | 2.4 µs | 21.9 µs |
| AVX2 | 5.0 µs | 24.7 µs |
| AVX2, `-fno-tree-loop-distribution` | 2.4 µs | 21.3 µs |

The SoA arm has nothing to gather, because each axis is already its own array. The benchmark keeps the plain AVX2 flags, since that is what a project gets by default. AVX2 itself is not the default here: a binary built with it does not run on CPUs without AVX2.

## The pool: `include/tick/slot_map.hpp`

A fixed-capacity slot map with generational handles:

- **Packed storage.** Live objects sit at the front of one array, so the per-tick update is a linear walk. `remove()` swaps the last object into the hole in O(1).
- **Handles, not pointers.** Objects move when another is removed, so callers hold a `Handle {slot, generation}`, and the slot table maps it to wherever the object lives now.
- **Stale handles are caught.** Each removal bumps the slot's generation. A handle to a dead object whose slot was reused returns `nullptr` instead of quietly reading the new occupant, which is a classic use-after-free in entity systems.
- **No allocation after construction.** Every buffer is sized once. When the pool is full, `create()` returns an invalid handle instead of growing, so a tick can never stall on the allocator.

## Build and run

```bash
cmake -S . -B build          # Release by default; warnings are errors
cmake --build build
ctest --test-dir build       # 46 checks: SlotMap, SoA columns, packet traffic, all three worlds bit-identical
./build/tick_bench           # the three sizes above
./build/tick_bench_novec     # same, auto-vectorizer off (GCC/Clang only)
./build/tick_bench_avx2      # same, 32-byte AVX2 vectors (x86 with AVX2 only)
./build/tick_bench --packets 1   # busy allocator: packet traffic between ticks
./build/tick_bench --players 20000 --shots 3000 --life 96 --ticks 3840 --rounds 3
./build/tick_bench --ticks 256 --rounds 1   # a quick look, a few seconds
```

Visual Studio builds Debug unless told otherwise, so on Windows:

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
.\build\Release\tick_bench.exe
```

Windows can run a background or minimised process in a power-saving mode. On this laptop that made every tick 2-5.6x slower: at 530,000 entities the heap median read 16.6 ms, over the 7.8 ms budget, when it is really 4.5 ms. `tick_bench` now opts out of that mode, and the MSVC build then gives 4.5 / 3.2 / 1.0 ms for heap / pool / SoA, close to the GCC results above ([raw output](results/bench-2026-12-16-windows-throttling.txt)).

CI builds with GCC, Clang and MSVC (warnings as errors), runs the tests, and runs them again under AddressSanitizer and UBSan.

## Layout

```
include/tick/slot_map.hpp   the pool
include/tick/world.hpp      Entity (64 B, one cache line), the workload, HeapWorld, PoolWorld, SoaWorld
include/tick/traffic.hpp    packet traffic for the busy-allocator runs
src/bench.cpp               per-tick timing, percentiles, budget misses, checksum check
src/wasm_api.cpp            the three worlds for the browser demo (docs/site, scripts/build-wasm.sh)
tests/test_slot_map.cpp     create/get/remove, packing, stale handles, full pool, SoA columns, worlds identical
```

## Next

- Replace the modelled packet traffic with an allocation trace from a real server.

## License

[MIT](LICENSE)
