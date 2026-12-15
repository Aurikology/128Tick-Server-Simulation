// Other allocations a live server makes between simulation steps: packets and strings that come
// and go in mixed sizes. They leave holes all over the heap, and later `new Entity` calls land in
// those holes instead of next to each other.
//
// Every arm of the benchmark gets the same traffic from the same seed, outside the timed region,
// so a tick is charged for where its entities ended up, not for the packets' own malloc calls.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "tick/world.hpp"

namespace tick {

class PacketTraffic {
public:
    static constexpr std::uint32_t kMinBytes = 32, kMaxBytes = 543;

    // `live` buffers are in flight at all times; each step() replaces `per_step` random ones.
    PacketTraffic(std::uint32_t live, std::uint32_t per_step, std::uint64_t seed)
        : rng_(seed), per_step_(live ? per_step : 0), live_(live) {
        for (auto& p : live_) p = packet();
    }

    void step() {
        for (std::uint32_t i = 0; i < per_step_; ++i) {
            auto& slot = live_[rng_.next() % live_.size()];
            slot.reset();  // sent: freed first, so its hole is up for grabs
            slot = packet();
        }
    }

    std::size_t live() const { return live_.size(); }
    // Sum of the first byte of every buffer: same seed, same traffic.
    std::uint64_t fingerprint() const {
        std::uint64_t s = 0;
        for (const auto& p : live_) s = s * 31 + p[0];
        return s;
    }

private:
    std::unique_ptr<unsigned char[]> packet() {
        const std::uint32_t r = rng_.next();
        const std::uint32_t bytes = kMinBytes + r % (kMaxBytes - kMinBytes + 1);
        std::unique_ptr<unsigned char[]> p(new unsigned char[bytes]);
        p[0] = static_cast<unsigned char>(r >> 24);  // touch it, so the allocation is real
        return p;
    }

    Rng rng_;
    std::uint32_t per_step_;
    std::vector<std::unique_ptr<unsigned char[]>> live_;
};

}  // namespace tick
