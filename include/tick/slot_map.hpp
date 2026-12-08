// A fixed-capacity object pool with generational handles (a "slot map").
//
// Live objects are packed at the front of one array, so a tick that updates every entity walks
// contiguous memory. Removing swaps the last object into the hole (O(1)), which means an
// object's position in the array changes; callers keep a Handle instead, and the slot table
// maps it to wherever the object lives now. Each slot carries a generation that bumps on every
// remove, so a handle to an object that died, and whose slot was reused, is detected as stale
// instead of silently reading the new occupant.
//
// Every buffer is sized once in the constructor: create() and remove() never allocate.
#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace tick {

struct Handle {
    std::uint32_t slot = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t generation = 0;
    bool valid() const { return slot != std::numeric_limits<std::uint32_t>::max(); }
    friend bool operator==(Handle a, Handle b) { return a.slot == b.slot && a.generation == b.generation; }
};

template <class T>
class SlotMap {
public:
    explicit SlotMap(std::uint32_t capacity) : slots_(capacity), owner_(capacity) {
        if (capacity == 0 || capacity == std::numeric_limits<std::uint32_t>::max())
            throw std::invalid_argument("SlotMap capacity must be between 1 and 2^32 - 2");
        data_.reserve(capacity);
        free_.reserve(capacity);
        for (std::uint32_t s = capacity; s-- > 0;) free_.push_back(s);  // hand out slot 0 first
    }

    // Constructs a T in place. Returns an invalid Handle when the pool is full: a server tick
    // must not allocate, so running out is the caller's decision (drop, or size up next match).
    template <class... Args>
    Handle create(Args&&... args) {
        if (free_.empty()) return {};
        const std::uint32_t s = free_.back();
        free_.pop_back();
        slots_[s].dense = static_cast<std::uint32_t>(data_.size());
        owner_[data_.size()] = s;
        data_.emplace_back(std::forward<Args>(args)...);
        return {s, slots_[s].generation};
    }

    bool alive(Handle h) const {
        return h.slot < slots_.size() && slots_[h.slot].generation == h.generation &&
               slots_[h.slot].dense != kDead;
    }

    T* get(Handle h) { return alive(h) ? &data_[slots_[h.slot].dense] : nullptr; }
    const T* get(Handle h) const { return alive(h) ? &data_[slots_[h.slot].dense] : nullptr; }

    // Removes the object; false if the handle was already stale.
    bool remove(Handle h) {
        if (!alive(h)) return false;
        const std::uint32_t hole = slots_[h.slot].dense;
        const std::uint32_t last = static_cast<std::uint32_t>(data_.size() - 1);
        if (hole != last) {
            data_[hole] = std::move(data_[last]);
            owner_[hole] = owner_[last];
            slots_[owner_[hole]].dense = hole;
        }
        data_.pop_back();
        slots_[h.slot].dense = kDead;
        ++slots_[h.slot].generation;  // every handle to the old occupant is now stale
        free_.push_back(h.slot);
        return true;
    }

    // The handle of the object at dense index i (for removing while iterating).
    Handle handle_at(std::uint32_t i) const { return {owner_[i], slots_[owner_[i]].generation}; }

    std::uint32_t size() const { return static_cast<std::uint32_t>(data_.size()); }
    std::uint32_t capacity() const { return static_cast<std::uint32_t>(slots_.size()); }
    T* begin() { return data_.data(); }
    T* end() { return data_.data() + data_.size(); }
    const T* begin() const { return data_.data(); }
    const T* end() const { return data_.data() + data_.size(); }

private:
    static constexpr std::uint32_t kDead = std::numeric_limits<std::uint32_t>::max();
    struct Slot {
        std::uint32_t dense = kDead;   // where the object lives in data_, or kDead
        std::uint32_t generation = 0;
    };
    std::vector<T> data_;               // live objects, packed
    std::vector<Slot> slots_;           // handle.slot -> dense index
    std::vector<std::uint32_t> owner_;  // dense index -> slot (to fix the slot after a swap)
    std::vector<std::uint32_t> free_;   // free slots, used as a stack
};

}  // namespace tick
