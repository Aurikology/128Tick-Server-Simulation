// The benchmark's three worlds behind a C interface, for the browser demo in docs/site.
// JavaScript does the timing: it calls tk_run for a batch of ticks and reads its own clock.
#include <variant>

#include "tick/world.hpp"

#include <emscripten/emscripten.h>

using namespace tick;

namespace {
struct World {
    std::variant<std::monostate, HeapWorld, PoolWorld, SoaWorld> v;
};
}  // namespace

extern "C" {

// layout: 0 heap, 1 pool, 2 structure of arrays
EMSCRIPTEN_KEEPALIVE World* tk_create(int layout, std::uint32_t players, std::uint32_t shots, std::uint32_t seed) {
    auto* w = new World;
    const Workload load{players, shots, 96, seed};
    if (layout == 0) w->v.emplace<HeapWorld>(load);
    else if (layout == 1) w->v.emplace<PoolWorld>(load);
    else w->v.emplace<SoaWorld>(load);
    return w;
}

EMSCRIPTEN_KEEPALIVE void tk_run(World* w, int ticks) {
    std::visit([ticks](auto& world) {
        if constexpr (requires { world.tick(); })
            for (int i = 0; i < ticks; ++i) world.tick();
    }, w->v);
}

EMSCRIPTEN_KEEPALIVE double tk_checksum(const World* w) {
    return std::visit([](const auto& world) -> double {
        if constexpr (requires { world.checksum(); }) return world.checksum();
        else return 0;
    }, w->v);
}

EMSCRIPTEN_KEEPALIVE std::uint32_t tk_entities(const World* w) {
    return std::visit([](const auto& world) -> std::uint32_t {
        if constexpr (requires { world.entities(); }) return static_cast<std::uint32_t>(world.entities());
        else return 0;
    }, w->v);
}

EMSCRIPTEN_KEEPALIVE void tk_destroy(World* w) { delete w; }

}  // extern "C"
