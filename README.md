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

## Results

`tick_bench --rounds 3`, 30 s of match time per round (3,840 ticks after 256 warm-up ticks). Each figure is the median of the 3 rounds, with the arms alternating. Intel i5-14450HX (20 MB L3), GCC 13.3, `-O3`, WSL2 Ubuntu 24.04 ([raw output](results/bench-2026-12-08.txt)).

| Size | Entities | Heap: median / p99 per tick | Pool: median / p99 per tick | Speedup (median) | Ticks over 7.8 ms (heap / pool) |
|---|---|---|---|---|---|
| small: 1,000 players | 10,600 | 22.5 / 40.0 µs | 20.7 / 36.4 µs | 1.09x | 0 / 0 |
| medium: 10,000 players | 106,000 | 366 / 767 µs | 293 / 705 µs | 1.25x | 1 / 0 |
| large: 50,000 players | 530,000 | 4,178 / 6,642 µs | 3,232 / 5,082 µs | 1.29x | 5 / 2 |

**What this shows.**
- At 10k entities (680 KB) everything fits in cache, and the layout barely matters.
- Once the entities outgrow the caches (530k × 64 B = 34 MB, against a 20 MB L3), the pool is about 1.3x faster at the median and at p99.
- At the large size, the heap version missed the 7.8 ms budget on more ticks.

**What it does not show.**
- The gain is smaller than "pools are 10x faster" folklore. glibc's allocator hands freed 64-byte chunks back in LIFO order, so heap entities in a single-purpose process stay fairly close together.
- Each tick also does real work: an input per player, position integration and a random draw per entity. Memory is only part of the cost.
- A real server interleaves other allocations (packets, strings), which would scatter heap entities further. That is not modelled here.
- These numbers come from one laptop under WSL2. CI runs the benchmark only as a smoke test, because shared runners are too noisy to quote.

## Third arm: structure of arrays (2026-12-10)

`SoaWorld` keeps the same work and the same checksum, but stores each field in its own array. It splits a tick into passes. The random draws stay one serial pass in player order. Steering and position integration become flat loops over `float` arrays, which GCC vectorizes with 16-byte SSE vectors (`-fopt-info-vec` output is in the raw file). Integration reads 24 bytes per entity instead of a whole 64-byte line.

Two runs, same build. **The laptop was on battery with heavy background load**, so the absolute times are about 2x the table above and are not quoted. The three arms run back to back within each round, so the ratios are a fair comparison. ([raw output](results/bench-2026-12-10-soa.txt))

| Size | Pool vs heap (median) | SoA vs pool (median) | SoA vs pool (p99) |
|---|---|---|---|
| small: 10,600 entities | 1.21x | 1.60x | 1.86x |
| medium: 106,000 | 1.25x to 1.30x | 1.62x to 1.87x | 1.34x to 2.52x |
| large: 530,000 | 1.20x to 1.32x | 2.07x to 2.89x | 1.48x to 2.26x |

**What this shows.** Packing the entities contiguously (the pool) was worth about 1.2-1.3x. Splitting the fields apart was worth another 1.6-2.9x on top of that, and the gain was largest at the largest size, where the working set is far bigger than the L3 cache. For this loop, which bytes you stream matters more than whether they are contiguous.

**What it does not show.** The SoA arm changes two things at once: the layout, and loops that layout makes vectorizable. This benchmark does not separate them. The spread between runs comes from a loaded machine. Clean numbers on AC power are still to be measured.

## The pool: `include/tick/slot_map.hpp`

A fixed-capacity slot map with generational handles:

- **Packed storage.** Live objects sit at the front of one array, so the per-tick update is a linear walk. `remove()` swaps the last object into the hole in O(1).
- **Handles, not pointers.** Objects move when another is removed, so callers hold a `Handle {slot, generation}`, and the slot table maps it to wherever the object lives now.
- **Stale handles are caught.** Each removal bumps the slot's generation. A handle to a dead object whose slot was reused returns `nullptr` instead of quietly reading the new occupant, which is a classic use-after-free in entity systems.
- **No allocation after construction.** Every buffer is sized once. When the pool is full, `create()` returns an invalid handle instead of growing, so a tick can never stall on the allocator.

## Build and run

```bash
cmake -S . -B build          # Release by default; -Werror on GCC/Clang, /WX on MSVC
cmake --build build
ctest --test-dir build       # 41 checks: SlotMap, SoA columns, all three worlds bit-identical
./build/tick_bench           # the three sizes above
./build/tick_bench --players 20000 --shots 3000 --life 96 --ticks 3840 --rounds 3
```

CI builds with GCC and Clang (warnings as errors), runs the tests, and runs them again under AddressSanitizer and UBSan.

## Layout

```
include/tick/slot_map.hpp   the pool
include/tick/world.hpp      Entity (64 B, one cache line), the workload, HeapWorld, PoolWorld, SoaWorld
src/bench.cpp               per-tick timing, percentiles, budget misses, checksum check
tests/test_slot_map.cpp     create/get/remove, packing, stale handles, full pool, SoA columns, worlds identical
```

## Next

- Re-run all three arms on AC power with the machine idle, and replace both tables with one.
- Split the SoA gain into its two parts: run the SoA arm with vectorization off (`-fno-tree-vectorize`).
- Model a busy allocator: interleave short-lived packet-sized allocations, to measure how much heap scatter real servers add.

## License

[MIT](LICENSE)
