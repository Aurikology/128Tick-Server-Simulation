// The simulated server state and one 128 Hz tick, in two memory layouts:
//
//   HeapWorld  every entity is its own `new` allocation, tracked by a vector of pointers.
//              The way a quick prototype is usually written.
//   PoolWorld  every entity lives in one SlotMap: packed, allocated once at startup.
//
// Both run the identical workload from the same seed: players move every tick, and players
// fire projectiles that fly for a while and then expire, so entities are created and destroyed
// all match long. The checksum after the run must match between the two, which proves they did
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

}  // namespace tick
