// The simulated server state and one 128 Hz tick, in three memory layouts:
//
//   HeapWorld  every entity is its own `new` allocation, tracked by a vector of pointers.
//              The way a quick prototype is usually written.
//   PoolWorld  every entity lives in one SlotMap: packed, allocated once at startup.
//   SoaWorld   structure of arrays: one array per field, allocated once at startup.
//
// All three run the identical workload from the same seed: players move every tick, and players
// fire projectiles that fly for a while and then expire, so entities are created and destroyed
// all match long. The checksum after the run must match across all three, which proves they did
// the same work.
#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "tick/slot_map.hpp"

namespace tick {

inline constexpr int kTickRate = 128;
inline constexpr double kTickBudgetUs = 1e6 / kTickRate;  // 7,812.5 us per tick
inline constexpr float kDt = 1.0f / kTickRate;

// 64 bytes: one cache line per entity on x86-64.
struct Entity {
    float px = 0, py = 0, pz = 0;
    float vx = 0, vy = 0, vz = 0;
    float health = 100;
    std::uint32_t kind = 0;        // 0 = player, 1 = projectile
    std::uint32_t ticks_left = 0;  // projectile lifetime
    std::uint32_t owner = 0;
    std::uint32_t input = 0;       // last input bits applied
    std::uint32_t pad[5] = {};
};
static_assert(sizeof(Entity) == 64, "one entity per cache line");

// Small deterministic generator (both worlds draw the same sequence).
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
    std::uint32_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return static_cast<std::uint32_t>(s >> 32);
    }
    float unit() { return static_cast<float>(next() >> 8) / 16777216.0f; }  // [0, 1)
};

struct Workload {
    std::uint32_t players = 1000;
    std::uint32_t shots_per_tick = 200;      // projectiles spawned each tick, across all players
    std::uint32_t projectile_ticks = 96;     // lifetime: 0.75 s at 128 Hz
    std::uint64_t seed = 128;
    // Steady state is about players + shots_per_tick * projectile_ticks entities.
    std::uint32_t capacity() const { return players + shots_per_tick * (projectile_ticks + 1); }
};

inline Entity make_player(Rng& r, std::uint32_t id) {
    Entity e;
    e.px = r.unit() * 200;
    e.py = r.unit() * 200;
    e.owner = id;
    return e;
}

inline Entity make_projectile(Rng& r, const Entity& shooter, std::uint32_t lifetime) {
    Entity e;
    e.kind = 1;
    e.px = shooter.px;
    e.py = shooter.py;
    e.pz = 1.5f;
    const float a = r.unit() * 6.2831853f;
    e.vx = std::cos(a) * 60;
    e.vy = std::sin(a) * 60;
    e.ticks_left = lifetime;
    e.owner = shooter.owner;
    return e;
}

// Players steer from a fresh input each tick; everything integrates position.
inline void step(Entity& e, Rng& r) {
    if (e.kind == 0) {
        e.input = r.next();
        e.vx = (static_cast<float>(e.input & 0xFF) - 127.5f) * 0.05f;
        e.vy = (static_cast<float>((e.input >> 8) & 0xFF) - 127.5f) * 0.05f;
    }
    e.px += e.vx * kDt;
    e.py += e.vy * kDt;
    e.pz += e.vz * kDt;
}

inline double fold(double acc, const Entity& e) {
    return acc + e.px * 1e-3 + e.py * 1e-6 + e.health * 1e-9 + e.kind;
}

class HeapWorld {
public:
    explicit HeapWorld(const Workload& w) : w_(w), rng_(w.seed) {
        for (std::uint32_t i = 0; i < w.players; ++i) players_.push_back(new Entity(make_player(rng_, i)));
    }
    ~HeapWorld() {
        for (auto* e : players_) delete e;
        for (auto* e : shots_) delete e;
    }
    HeapWorld(const HeapWorld&) = delete;
    HeapWorld& operator=(const HeapWorld&) = delete;

    void tick() {
        for (auto* e : players_) step(*e, rng_);
        for (std::uint32_t i = 0; i < shots_.size();) {  // fly, expire (swap-remove)
            Entity* e = shots_[i];
            step(*e, rng_);
            if (--e->ticks_left == 0) {
                delete e;
                shots_[i] = shots_.back();
                shots_.pop_back();
            } else {
                ++i;
            }
        }
        for (std::uint32_t k = 0; k < w_.shots_per_tick; ++k) {
            const Entity& shooter = *players_[rng_.next() % players_.size()];
            shots_.push_back(new Entity(make_projectile(rng_, shooter, w_.projectile_ticks)));
        }
    }

    std::size_t entities() const { return players_.size() + shots_.size(); }
    double checksum() const {
        double acc = 0;
        for (auto* e : players_) acc = fold(acc, *e);
        for (auto* e : shots_) acc = fold(acc, *e);
        return acc;
    }
    // Share of projectiles that sit more than a 4 KB page away from the one updated before them.
    // Near 0 the loop is almost a linear walk; near 1 every step is a jump.
    double scatter() const {
        if (shots_.size() < 2) return 0;
        std::size_t far = 0;
        for (std::size_t i = 1; i < shots_.size(); ++i) {
            const auto a = reinterpret_cast<std::uintptr_t>(shots_[i - 1]);
            const auto b = reinterpret_cast<std::uintptr_t>(shots_[i]);
            far += (a > b ? a - b : b - a) > 4096;
        }
        return static_cast<double>(far) / static_cast<double>(shots_.size() - 1);
    }

private:
    Workload w_;
    Rng rng_;
    std::vector<Entity*> players_, shots_;
};

class PoolWorld {
public:
    explicit PoolWorld(const Workload& w)
        : w_(w), rng_(w.seed), players_(w.players), shots_(w.capacity()) {
        player_handles_.reserve(w.players);
        for (std::uint32_t i = 0; i < w.players; ++i)
            player_handles_.push_back(players_.create(make_player(rng_, i)));
    }

    void tick() {
        for (Entity& e : players_) step(e, rng_);
        for (std::uint32_t i = 0; i < shots_.size();) {  // same order as HeapWorld
            Entity& e = shots_.begin()[i];
            step(e, rng_);
            if (--e.ticks_left == 0) {
                shots_.remove(shots_.handle_at(i));  // the last one moves into i: same as swap-remove
            } else {
                ++i;
            }
        }
        for (std::uint32_t k = 0; k < w_.shots_per_tick; ++k) {
            const Entity& shooter = players_.begin()[rng_.next() % players_.size()];
            shots_.create(make_projectile(rng_, shooter, w_.projectile_ticks));
        }
    }

    std::size_t entities() const { return players_.size() + shots_.size(); }
    double checksum() const {
        double acc = 0;
        for (const Entity& e : players_) acc = fold(acc, e);
        for (const Entity& e : shots_) acc = fold(acc, e);
        return acc;
    }

private:
    Workload w_;
    Rng rng_;
    SlotMap<Entity> players_, shots_;
    std::vector<Handle> player_handles_;
};

// Structure of arrays: each field in its own array, sized once at startup. A loop streams only
// the fields it touches (integration reads 24 B per entity instead of a 64 B line), and the
// flat float loops are simple enough for the compiler to vectorize.
struct Columns {
    std::vector<float> px, py, pz, vx, vy, vz, health;
    std::vector<std::uint32_t> ticks_left, owner, input;
    std::uint32_t n = 0;

    explicit Columns(std::uint32_t cap)
        : px(cap), py(cap), pz(cap), vx(cap), vy(cap), vz(cap), health(cap), ticks_left(cap),
          owner(cap), input(cap) {}

    std::uint32_t capacity() const { return static_cast<std::uint32_t>(px.size()); }

    bool push(const Entity& e) {  // no allocation: a full table refuses, like SlotMap
        if (n == capacity()) return false;
        px[n] = e.px; py[n] = e.py; pz[n] = e.pz;
        vx[n] = e.vx; vy[n] = e.vy; vz[n] = e.vz;
        health[n] = e.health; ticks_left[n] = e.ticks_left; owner[n] = e.owner; input[n] = e.input;
        ++n;
        return true;
    }

    void swap_remove(std::uint32_t i) {  // the last row moves into i, same order as the others
        --n;
        px[i] = px[n]; py[i] = py[n]; pz[i] = pz[n];
        vx[i] = vx[n]; vy[i] = vy[n]; vz[i] = vz[n];
        health[i] = health[n]; ticks_left[i] = ticks_left[n]; owner[i] = owner[n]; input[i] = input[n];
    }

    // One loop per axis: two arrays each, so GCC needs a single alias check to vectorize. With all
    // three axes in one loop it needs 15 and gives up (checked with -fopt-info-vec).
    void integrate() {
        axis(px.data(), vx.data(), n);
        axis(py.data(), vy.data(), n);
        axis(pz.data(), vz.data(), n);
    }
    static void axis(float* p, const float* v, std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i) p[i] += v[i] * kDt;
    }

    double fold_all(double acc, std::uint32_t kind) const {
        for (std::uint32_t i = 0; i < n; ++i) acc = acc + px[i] * 1e-3 + py[i] * 1e-6 + health[i] * 1e-9 + kind;
        return acc;
    }
};

// Same workload as HeapWorld and PoolWorld, same random sequence, same arithmetic per entity, so
// the checksum is bit-identical. step() is split into passes: the random draws stay one serial
// pass in player order, and everything after that is a flat loop over arrays.
class SoaWorld {
public:
    explicit SoaWorld(const Workload& w) : w_(w), rng_(w.seed), players_(w.players), shots_(w.capacity()) {
        for (std::uint32_t i = 0; i < w.players; ++i) players_.push(make_player(rng_, i));
    }

    void tick() {
        const std::uint32_t np = players_.n;
        for (std::uint32_t i = 0; i < np; ++i) players_.input[i] = rng_.next();  // serial: the RNG
        for (std::uint32_t i = 0; i < np; ++i) {                                  // steer
            const std::uint32_t in = players_.input[i];
            players_.vx[i] = (static_cast<float>(in & 0xFF) - 127.5f) * 0.05f;
            players_.vy[i] = (static_cast<float>((in >> 8) & 0xFF) - 127.5f) * 0.05f;
        }
        players_.integrate();
        shots_.integrate();  // projectiles draw no random numbers, so moving them first is exact
        for (std::uint32_t i = 0; i < shots_.n;) {  // expire: same swap-remove order as HeapWorld
            if (--shots_.ticks_left[i] == 0) {
                shots_.swap_remove(i);
            } else {
                ++i;
            }
        }
        for (std::uint32_t k = 0; k < w_.shots_per_tick; ++k) {
            const std::uint32_t s = rng_.next() % np;
            Entity shooter;
            shooter.px = players_.px[s];
            shooter.py = players_.py[s];
            shooter.owner = players_.owner[s];
            shots_.push(make_projectile(rng_, shooter, w_.projectile_ticks));
        }
    }

    std::size_t entities() const { return std::size_t(players_.n) + shots_.n; }
    double checksum() const { return shots_.fold_all(players_.fold_all(0, 0), 1); }

private:
    Workload w_;
    Rng rng_;
    Columns players_, shots_;
};

}  // namespace tick
