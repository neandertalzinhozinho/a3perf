#pragma once
#include <cstdint>
#include <atomic>
#include <array>
#include <mutex>

namespace a3perf {
// A single snapshot avoids mixing bounds and stride across submissions.
// Matching delayed callbacks to their original batch is a separate requirement.
struct VisBatch {
    uint64_t bounds = 0;
    static constexpr VisBatch make(int32_t first, int32_t end) noexcept {
        if (first < 0 || end <= first || end - first <= 192) return {};
        return {(uint64_t(first) << 32) | uint32_t(end)};
    }
    constexpr uint32_t first() const noexcept { return uint32_t(bounds >> 32); }
    constexpr uint32_t end() const noexcept { return uint32_t(bounds); }
    constexpr uint32_t size() const noexcept { return end() - first(); }
    constexpr uint32_t stride() const noexcept { return (size() + 95u) / 96u; }
    constexpr uint32_t chunks() const noexcept {
        return bounds ? (size() + stride() - 1u) / stride() : 0;
    }
    struct Range { uint32_t begin, stop; };
    constexpr Range range(uint32_t index) const noexcept {
        if (index >= chunks()) return {end(), end()};
        const auto start = first() + index * stride();
        return {start, start + stride() < end() ? start + stride() : end()};
    }
};

// Project-owned tasks carry a ticket by value. Never infer identity from
// the owner or deadline. A zero ticket requests the original ungrouped path.
template<unsigned Capacity>
class VisBatchQueue {
    static_assert(Capacity > 0);
    struct Slot {
        VisBatch plan{};
        uint64_t generation = 0;
        std::array<uint64_t, 2> taken{};
        unsigned remaining = 0;
    };
    std::array<Slot, Capacity> slots_{};
    std::mutex mutex_;
public:
    struct Ticket {
        unsigned slot{};
        uint64_t generation{};
        explicit operator bool() const noexcept { return generation != 0; }
    };
    Ticket reserve(VisBatch plan) {
        if (!plan.bounds || plan.end() > INT32_MAX || plan.first() >= plan.end() ||
            plan.size() <= 192) return {};
        std::lock_guard lock(mutex_);
        for (unsigned i = 0; i < Capacity; ++i) {
            auto& slot = slots_[i];
            if (slot.remaining || slot.generation == UINT64_MAX) continue;
            slot = {plan, slot.generation + 1, {}, plan.chunks()};
            return {i, slot.generation};
        }
        return {};
    }
    // Return by value so the final claimant can immediately release the slot.
    // Empty ranges are rejected work, never a request to run a native index.
    VisBatch::Range take(Ticket ticket, uint32_t index) {
        if (!ticket || ticket.slot >= Capacity) return {};
        std::lock_guard lock(mutex_);
        auto& slot = slots_[ticket.slot];
        if (ticket.generation != slot.generation || !slot.remaining ||
            index >= slot.plan.chunks()) return {};
        auto& word = slot.taken[index / 64];
        const auto bit = uint64_t{1} << (index % 64);
        if (word & bit) return {};
        word |= bit;
        --slot.remaining;
        return slot.plan.range(index);
    }
};

// Diagnostic only. Stop attributing arrivals once two submissions overlap.
// A non-grouped submission can displace a pending grouped batch too.
class VisBatchWindow {
    static constexpr uint32_t ambiguous = UINT32_MAX;
    std::atomic<uint32_t> remaining_{0};
public:
    bool observe_submit(VisBatch plan) noexcept {
        uint32_t expected = 0;
        if (remaining_.compare_exchange_strong(expected, plan.chunks(),
                                               std::memory_order_acq_rel)) return true;
        remaining_.store(ambiguous, std::memory_order_release);
        return false;
    }
    void observe_snapshot() noexcept {
        auto n = remaining_.load(std::memory_order_acquire);
        while (n && n != ambiguous &&
               !remaining_.compare_exchange_weak(n, n - 1, std::memory_order_acq_rel)) {}
    }
    bool overlap_seen() const noexcept {
        return remaining_.load(std::memory_order_acquire) == ambiguous;
    }
};
}
