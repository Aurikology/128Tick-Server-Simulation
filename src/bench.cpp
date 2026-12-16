// Runs the same 128 Hz workload in HeapWorld, PoolWorld and SoaWorld and reports per-tick time (us).
//
//   tick_bench                         the three preset sizes, 2 rounds each, arms alternating
//   tick_bench --players 10000 --shots 2000 --life 96 --ticks 3840 --rounds 3
//   tick_bench --packets 1             busy allocator: 1 packet per player per tick, 4 per player live
//
// Each round runs one world for `ticks` ticks after `warmup` ticks; the arms alternate so clock
// and thermal drift hit both. A tick is timed alone (steady_clock around tick()), so the numbers
// are per-tick latency, the thing a 7.8 ms budget is about, not a throughput average.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#include "tick/traffic.hpp"
#include "tick/world.hpp"

#ifdef _WIN32  // last: its macros clash with ordinary names
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using namespace tick;
using Clock = std::chrono::steady_clock;

namespace {

struct Stats {
    double median = 0, p99 = 0, max = 0;
    int over_budget = 0;
    std::size_t entities = 0;
    double checksum = 0;
    double scatter = 0;  // HeapWorld only
};

std::uint32_t packets_per_player = 0;  // --packets

template <class World>
Stats run(const Workload& w, int warmup, int ticks) {
    PacketTraffic traffic(packets_per_player ? 4 * w.players : 0, packets_per_player * w.players, w.seed + 1);
    World world(w);
    for (int i = 0; i < warmup; ++i) {
        traffic.step();
        world.tick();
    }
    std::vector<double> us;
    us.reserve(static_cast<std::size_t>(ticks));
    for (int i = 0; i < ticks; ++i) {
        traffic.step();  // between ticks, not timed
        const auto t0 = Clock::now();
        world.tick();
        us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
    }
    Stats s;
    s.entities = world.entities();
    s.checksum = world.checksum();
    if constexpr (requires { world.scatter(); }) s.scatter = world.scatter();
    s.over_budget = static_cast<int>(std::count_if(us.begin(), us.end(), [](double x) { return x > kTickBudgetUs; }));
    std::sort(us.begin(), us.end());
    s.median = us[us.size() / 2];
    s.p99 = us[std::min(us.size() - 1, us.size() * 99 / 100)];
    s.max = us.back();
    return s;
}

// Windows may run a background or minimised process in a power-saving mode, at a fraction of full
// clock speed. A benchmark has to opt out, or it times the power policy.
void use_full_speed() {
#ifdef _WIN32
    PROCESS_POWER_THROTTLING_STATE state{PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                         PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
    if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof state))
        std::fprintf(stderr, "warning: could not turn off Windows power throttling; times may be slow\n");
#endif
}

double median_of(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int bench(const char* name, const Workload& w, int warmup, int ticks, int rounds) {
    std::vector<double> hm, pm, sm, hp, pp, sp;
    Stats h, p, s;
    for (int r = 0; r < rounds; ++r) {  // arms alternate within each round
        h = run<HeapWorld>(w, warmup, ticks);
        p = run<PoolWorld>(w, warmup, ticks);
        s = run<SoaWorld>(w, warmup, ticks);
        hm.push_back(h.median); pm.push_back(p.median); sm.push_back(s.median);
        hp.push_back(h.p99); pp.push_back(p.p99); sp.push_back(s.p99);
    }
    const bool same = h.checksum == p.checksum && h.entities == p.entities && s.checksum == p.checksum &&
                      s.entities == p.entities;
    const double H = median_of(hm), P = median_of(pm), S = median_of(sm);
    std::printf("%-7s %9zu %9.1f %9.1f %9.1f %9.1f %9.1f %9.1f %6.2fx %6.2fx  %d/%d/%d  %s  %.0f%%\n", name, p.entities, H,
                median_of(hp), P, median_of(pp), S, median_of(sp), H / P, P / S, h.over_budget, p.over_budget,
                s.over_budget, same ? "same" : "DIFFERENT", h.scatter * 100);
    return same ? 0 : 1;
}

void header(int warmup, int ticks, int rounds) {
    std::printf("128 Hz: %.1f us budget per tick. %d warm-up + %d timed ticks per round, %d rounds, "
                "median of rounds.\n\n",
                kTickBudgetUs, warmup, ticks, rounds);
    if (packets_per_player)
        std::printf("Busy allocator: %u packet(s) per player replaced between ticks, 4 per player live, %u-%u B.\n\n",
                    packets_per_player, PacketTraffic::kMinBytes, PacketTraffic::kMaxBytes);
    std::printf("%-7s %9s %9s %9s %9s %9s %9s %9s %7s %7s  %s  %s  %s\n", "size", "entities", "heap med", "heap p99",
                "pool med", "pool p99", "soa med", "soa p99", "pool/h", "soa/p", "over budget h/p/s", "checksum", "heap scatter");
}

constexpr const char* kUsage =
    "usage: tick_bench [--players N] [--shots per-tick] [--life ticks] [--packets per-player]\n"
    "                  [--ticks N] [--warmup N] [--rounds N] [--seed N]\n"
    "With no --players, --shots or --life it runs the three preset sizes, which takes a minute or two.\n"
    "A quick look: tick_bench --ticks 256 --rounds 1";

constexpr std::uint64_t kMaxEntities = 50'000'000;  // about 3 GB per world

struct Limit { const char* flag; long long lo, hi; };
constexpr Limit kLimits[] = {
    {"--players", 1, 50'000'000}, {"--shots", 0, 50'000'000}, {"--life", 1, 1'000'000},
    {"--packets", 0, 64},         {"--ticks", 1, 10'000'000}, {"--warmup", 0, 10'000'000},
    {"--rounds", 1, 1000},        {"--seed", 0, std::numeric_limits<long long>::max()},
};

}  // namespace

int main(int argc, char** argv) {
    Workload w;
    int warmup = 2 * kTickRate, ticks = 30 * kTickRate, rounds = 2;
    bool custom = false;
    for (int i = 1; i < argc; i += 2) {
        const std::string k = argv[i];
        if (k == "--help" || k == "-h") { std::puts(kUsage); return 0; }
        // A flag with no value, or one that is not a whole number in range, must not start the
        // default run (a minute or two) or turn into a 4-billion-player one.
        const auto it = std::find_if(std::begin(kLimits), std::end(kLimits), [&](const Limit& l) { return k == l.flag; });
        if (it == std::end(kLimits)) { std::fprintf(stderr, "unknown flag %s\n%s\n", k.c_str(), kUsage); return 2; }
        char* end = nullptr;
        const long long v = i + 1 < argc ? std::strtoll(argv[i + 1], &end, 10) : 0;
        if (i + 1 >= argc || end == argv[i + 1] || *end != '\0' || v < it->lo || v > it->hi) {
            std::fprintf(stderr, "%s needs a whole number from %lld to %lld\n", it->flag, it->lo, it->hi);
            return 2;
        }
        if (k == "--players") { w.players = static_cast<std::uint32_t>(v); custom = true; }
        else if (k == "--shots") { w.shots_per_tick = static_cast<std::uint32_t>(v); custom = true; }
        else if (k == "--life") { w.projectile_ticks = static_cast<std::uint32_t>(v); custom = true; }
        else if (k == "--packets") packets_per_player = static_cast<std::uint32_t>(v);
        else if (k == "--seed") w.seed = static_cast<std::uint64_t>(v);
        else if (k == "--ticks") ticks = static_cast<int>(v);
        else if (k == "--warmup") warmup = static_cast<int>(v);
        else rounds = static_cast<int>(v);
    }
    if (std::uint64_t{w.players} + std::uint64_t{w.shots_per_tick} * (w.projectile_ticks + 1ull) > kMaxEntities) {
        std::fprintf(stderr, "players + shots x life must be at most %llu entities\n",
                     static_cast<unsigned long long>(kMaxEntities));
        return 2;
    }
#if !defined(NDEBUG)
    std::fprintf(stderr, "warning: built without optimisation, so these times mean nothing. Build Release.\n");
#endif
    use_full_speed();
    header(warmup, ticks, rounds);
    if (custom) return bench("custom", w, warmup, ticks, rounds);
    int bad = 0;
    bad |= bench("small", {1000, 100, 96, w.seed}, warmup, ticks, rounds);       // ~10.7k entities
    bad |= bench("medium", {10000, 1000, 96, w.seed}, warmup, ticks, rounds);    // ~107k
    bad |= bench("large", {50000, 5000, 96, w.seed}, warmup, ticks, rounds);     // ~535k, ~34 MB
    return bad;
}
