// Tests for SlotMap and for the two worlds doing identical work. No framework: each check
// prints and counts failures, and the exit code is the failure count.
#include <cstdio>
#include <string>
#include <vector>

#include "tick/slot_map.hpp"
#include "tick/traffic.hpp"
#include "tick/world.hpp"

using namespace tick;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL  %s\n", what.c_str());
    }
}

static void create_get_remove() {
    SlotMap<int> m(4);
    const Handle a = m.create(10), b = m.create(20), c = m.create(30);
    check(m.size() == 3 && m.capacity() == 4, "three created, capacity four");
    check(m.get(a) && *m.get(a) == 10 && *m.get(b) == 20 && *m.get(c) == 30, "get returns each value");
    check(m.remove(a), "remove a live handle");
    check(!m.alive(a) && m.get(a) == nullptr, "removed handle is dead");
    check(!m.remove(a), "removing twice fails");
    check(*m.get(b) == 20 && *m.get(c) == 30, "survivors still found after the swap-remove");
    check(m.size() == 2, "size drops");
}

static void packed_after_removes() {
    SlotMap<int> m(8);
    std::vector<Handle> h;
    for (int i = 0; i < 8; ++i) h.push_back(m.create(i));
    for (int i = 0; i < 8; i += 2) m.remove(h[i]);
    int sum = 0, n = 0;
    for (int v : m) { sum += v; ++n; }
    check(n == 4 && sum == 1 + 3 + 5 + 7, "iteration sees exactly the live objects, packed");
    for (int i = 1; i < 8; i += 2) check(m.get(h[i]) && *m.get(h[i]) == i, "odd handle " + std::to_string(i) + " intact");
}

static void stale_handle_after_reuse() {
    SlotMap<int> m(1);
    const Handle old = m.create(1);
    m.remove(old);
    const Handle fresh = m.create(2);
    check(fresh.slot == old.slot, "slot is reused");
    check(!(fresh == old), "generation differs");
    check(m.get(old) == nullptr, "old handle does not read the new occupant");
    check(m.get(fresh) && *m.get(fresh) == 2, "new handle reads the new occupant");
}

static void full_pool_refuses() {
    SlotMap<int> m(2);
    m.create(1);
    m.create(2);
    const Handle h = m.create(3);
    check(!h.valid() && m.size() == 2, "a full pool returns an invalid handle and does not grow");
    check(m.get(Handle{}) == nullptr && !m.remove(Handle{}), "the invalid handle is never alive");
}

static void handle_at_matches() {
    SlotMap<int> m(5);
    std::vector<Handle> h;
    for (int i = 0; i < 5; ++i) h.push_back(m.create(i * 10));
    m.remove(h[1]);
    for (std::uint32_t i = 0; i < m.size(); ++i)
        check(*m.get(m.handle_at(i)) == m.begin()[i], "handle_at(" + std::to_string(i) + ") points at dense slot");
}

static void no_reallocation() {
    SlotMap<int> m(1000);
    m.create(0);
    const int* base = m.begin();
    for (int i = 1; i < 1000; ++i) m.create(i);
    check(m.begin() == base, "storage never moves: create() does not reallocate");
}

static void bad_capacity_throws() {
    bool threw = false;
    try { SlotMap<int> m(0); } catch (const std::invalid_argument&) { threw = true; }
    check(threw, "capacity 0 is rejected");
}

static void worlds_do_identical_work() {
    for (Workload w : {Workload{50, 7, 5, 1}, Workload{300, 40, 96, 2}}) {
        HeapWorld heap(w);
        PoolWorld pool(w);
        SoaWorld soa(w);
        for (int t = 0; t < 400; ++t) {
            heap.tick();
            pool.tick();
            soa.tick();
        }
        check(heap.entities() == pool.entities(), "same entity count after 400 ticks");
        check(heap.checksum() == pool.checksum(), "bit-identical checksum after 400 ticks");
        check(soa.entities() == pool.entities(), "SoA: same entity count after 400 ticks");
        check(soa.checksum() == pool.checksum(), "SoA: bit-identical checksum after 400 ticks");
        check(pool.entities() == w.players + std::size_t(w.shots_per_tick) * w.projectile_ticks,
              "steady state is players + shots * lifetime");
    }
}

static void columns_swap_remove_and_full() {
    Columns c(3);
    for (std::uint32_t i = 0; i < 3; ++i) {
        Entity e;
        e.px = static_cast<float>(i);
        e.owner = i;
        check(c.push(e), "push " + std::to_string(i) + " fits");
    }
    check(!c.push(Entity{}) && c.n == 3, "a full table refuses and does not grow");
    const float* base = c.px.data();
    c.swap_remove(0);
    check(c.n == 2 && c.px[0] == 2.0f && c.owner[0] == 2, "swap_remove moves the last row into the hole");
    check(c.px[1] == 1.0f && c.owner[1] == 1, "the other row is untouched");
    check(c.px.data() == base, "storage never moves");
}

static void packet_traffic_is_deterministic() {
    PacketTraffic a(64, 32, 9), b(64, 32, 9), off(0, 32, 9);
    const auto before = a.fingerprint();
    for (int i = 0; i < 50; ++i) { a.step(); b.step(); off.step(); }
    check(a.fingerprint() == b.fingerprint(), "same seed, same packet traffic");
    check(a.fingerprint() != before, "step() replaces packets");
    check(a.live() == 64 && off.live() == 0, "live packet count never changes; 0 switches it off");
}

static void traffic_does_not_touch_the_simulation() {
    const Workload w{200, 30, 20, 3};
    HeapWorld quiet(w), busy(w);
    PacketTraffic traffic(4 * w.players, w.players, 7);
    for (int t = 0; t < 200; ++t) { quiet.tick(); traffic.step(); busy.tick(); }
    check(quiet.checksum() == busy.checksum(), "packet traffic leaves the simulation bit-identical");
    check(busy.scatter() >= 0 && busy.scatter() <= 1, "scatter is a share");
}

int main() {
    packet_traffic_is_deterministic();
    traffic_does_not_touch_the_simulation();
    create_get_remove();
    packed_after_removes();
    stale_handle_after_reuse();
    full_pool_refuses();
    handle_at_matches();
    no_reallocation();
    bad_capacity_throws();
    columns_swap_remove_and_full();
    worlds_do_identical_work();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures;
}
