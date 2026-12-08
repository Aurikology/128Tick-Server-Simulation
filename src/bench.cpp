// Runs the same 128 Hz workload in HeapWorld and PoolWorld and reports per-tick time.
//
//   tick_bench                         the three preset sizes, 2 rounds each, arms alternating
//   tick_bench --players 10000 --shots 2000 --life 96 --ticks 3840 --rounds 3
//
// Each round runs one world for `ticks` ticks after `warmup` ticks; the arms alternate so clock
// and thermal drift hit both. A tick is timed alone (steady_clock around tick()), so the numbers
// are per-tick latency, the thing a 7.8 ms budget is about, not a throughput average.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "tick/world.hpp"

using namespace tick;
using Clock = std::chrono::steady_clock;

namespace {

struct Stats {
    double median = 0, p99 = 0, max = 0;
    int over_budget = 0;
    std::size_t entities = 0;
    double checksum = 0;
};

template <class World>
Stats run(const Workload& w, int warmup, int ticks) {
    World world(w);
    for (int i = 0; i < warmup; ++i) world.tick();
    std::vector<double> us;
    us.reserve(static_cast<std::size_t>(ticks));
    for (int i = 0; i < ticks; ++i) {
        const auto t0 = Clock::now();
        world.tick();
        us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
    }
    Stats s;
    s.entities = world.entities();
    s.checksum = world.checksum();
    s.over_budget = static_cast<int>(std::count_if(us.begin(), us.end(), [](double x) { return x > kTickBudgetUs; }));
    std::sort(us.begin(), us.end());
    s.median = us[us.size() / 2];
    s.p99 = us[std::min(us.size() - 1, us.size() * 99 / 100)];
    s.max = us.back();
    return s;
}

double median_of(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int bench(const char* name, const Workload& w, int warmup, int ticks, int rounds) {
    std::vector<double> heap_med, pool_med, heap_p99, pool_p99;
    Stats h, p;
    for (int r = 0; r < rounds; ++r) {
        h = run<HeapWorld>(w, warmup, ticks);
        p = run<PoolWorld>(w, warmup, ticks);
        heap_med.push_back(h.median);
        pool_med.push_back(p.median);
        heap_p99.push_back(h.p99);
        pool_p99.push_back(p.p99);
    }
    const bool same = h.checksum == p.checksum && h.entities == p.entities;
    const double hm = median_of(heap_med), pm = median_of(pool_med);
    std::printf("%-7s %9zu %12.1f %10.1f %12.1f %10.1f %7.2fx %6d/%-6d %s\n", name, p.entities, hm,
                median_of(heap_p99), pm, median_of(pool_p99), hm / pm, h.over_budget, p.over_budget,
                same ? "same" : "DIFFERENT");
    return same ? 0 : 1;
}

void header(int warmup, int ticks, int rounds) {
    std::printf("128 Hz: %.1f us budget per tick. %d warm-up + %d timed ticks per round, %d rounds, "
                "median of rounds.\n\n",
                kTickBudgetUs, warmup, ticks, rounds);
    std::printf("%-7s %9s %12s %10s %12s %10s %8s %13s %s\n", "size", "entities", "heap med us",
                "heap p99", "pool med us", "pool p99", "speedup", "over budget", "checksum");
}

}  // namespace

int main(int argc, char** argv) {
    Workload w;
    int warmup = 2 * kTickRate, ticks = 30 * kTickRate, rounds = 2;
    bool custom = false;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string k = argv[i];
        const long v = std::strtol(argv[i + 1], nullptr, 10);
        if (k == "--players") { w.players = static_cast<std::uint32_t>(v); custom = true; }
        else if (k == "--shots") { w.shots_per_tick = static_cast<std::uint32_t>(v); custom = true; }
        else if (k == "--life") { w.projectile_ticks = static_cast<std::uint32_t>(v); custom = true; }
        else if (k == "--seed") w.seed = static_cast<std::uint64_t>(v);
        else if (k == "--ticks") ticks = static_cast<int>(v);
        else if (k == "--warmup") warmup = static_cast<int>(v);
        else if (k == "--rounds") rounds = static_cast<int>(v);
        else { std::fprintf(stderr, "unknown flag %s\n", k.c_str()); return 2; }
    }
    if (ticks < 1 || rounds < 1 || w.players < 1 || w.projectile_ticks < 1) {
        std::fprintf(stderr, "ticks, rounds, players and life must be at least 1\n");
        return 2;
    }
    header(warmup, ticks, rounds);
    if (custom) return bench("custom", w, warmup, ticks, rounds);
    int bad = 0;
    bad |= bench("small", {1000, 100, 96, w.seed}, warmup, ticks, rounds);       // ~10.7k entities
    bad |= bench("medium", {10000, 1000, 96, w.seed}, warmup, ticks, rounds);    // ~107k
    bad |= bench("large", {50000, 5000, 96, w.seed}, warmup, ticks, rounds);     // ~535k, ~34 MB
    return bad;
}
