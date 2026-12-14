#include "a3perf/usens_schedule.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

namespace a3perf {
namespace {

constexpr size_t kMaxTracked = 2048;
constexpr size_t kPromotionSlots = 6;
constexpr uint64_t kOverdue = 4;
constexpr uint64_t kFresh = 8;
constexpr uint32_t kConsistentSamples = 3;

bool agrees(double sample, double estimate) noexcept {
    return std::abs(sample - estimate) <= estimate * 0.35;
}

} // namespace

bool UsensSchedule::distinct_capture(std::span<void* const> units) noexcept {
    if (units.empty() || units.size() > kMaxTracked) return false;
    // Keep the caller's order intact for the sequential path.
    std::array<void*, kMaxTracked> sorted;
    auto end = std::copy(units.begin(), units.end(), sorted.begin());
    std::sort(sorted.begin(), end, std::less<void*>{});
    return std::find(sorted.begin(), end, nullptr) == end &&
           std::adjacent_find(sorted.begin(), end) == end;
}

void UsensSchedule::reset() noexcept {
    history_.clear();
    world_ = nullptr;
    frame_ = 0;
}

bool UsensSchedule::begin(void* world, std::span<void*> units, double ticks_per_ms) {
    if (world != world_ || units.size() > kMaxTracked) reset();
    world_ = world;
    ++frame_;
    stats_ = {};
    ticks_per_ms_ = ticks_per_ms;
    if (units.size() > kMaxTracked) return false;

    double sum = 0.0;
    for (void* unit : units) {
        if (!unit) continue;
        auto& history = history_[unit];
        if (history.seen == frame_) {
            // An ambiguous capture must retain the original RR order and no history.
            reset();
            stats_ = {};
            return false;
        }
        if (history.first_seen == 0) history.first_seen = frame_;
        history.seen = frame_;
        ++stats_.eligible;
        if (history.consistent >= kConsistentSamples && frame_ - history.last_completed <= kFresh) {
            ++stats_.predictable;
            sum += history.estimate;
        }
    }
    std::erase_if(history_, [&](const auto& entry) { return entry.second.seen != frame_; });
    if (stats_.predictable == 0 || stats_.predictable * 2 < stats_.eligible) return false;

    const double expensive = std::max(ticks_per_ms * 0.5, sum * 1.5 / stats_.predictable);
    const auto is_expensive = [&](const History& history) {
        return history.consistent >= kConsistentSamples && frame_ - history.last_completed <= kFresh &&
               history.estimate >= expensive;
    };
    if (std::none_of(history_.begin(), history_.end(), [&](const auto& entry) {
            return is_expensive(entry.second);
        })) return false;

    // Protect repeatedly skipped units before spending the remaining promotion slots on LPT.
    // Stable rotations keep every unselected unit in its original round-robin order.
    auto first = units.begin();
    for (size_t slot = 0; slot < kPromotionSlots && first != units.end(); ++slot, ++first) {
        auto best = units.end();
        uint64_t longest_wait = 0;
        double highest_cost = 0.0;
        for (auto it = first; it != units.end(); ++it) {
            if (!*it) continue;
            const auto& history = history_.find(*it)->second;
            const uint64_t age = frame_ - std::max(history.first_seen, history.last_completed);
            if (age >= kOverdue && age > longest_wait) {
                best = it;
                longest_wait = age;
            } else if (longest_wait == 0 && is_expensive(history) && history.estimate > highest_cost) {
                best = it;
                highest_cost = history.estimate;
            }
        }
        if (best == units.end()) break;
        if (longest_wait) ++stats_.overdue_promoted;
        else ++stats_.expensive_promoted;
        std::rotate(first, best, std::next(best));
    }
    return true;
}

UsensSchedule::Frame UsensSchedule::finish(std::span<void* const> units,
                                           std::span<const uint64_t> durations) {
    for (size_t i = 0; i < units.size(); ++i) {
        if (!units[i]) continue;
        const auto sample = static_cast<double>(durations[i]);
        if (sample > 0.0) {
            ++stats_.completed;
            const auto category = sample < ticks_per_ms_ * 0.5 ? 0u :
                                  sample < ticks_per_ms_ * 2.0 ? 1u :
                                  sample < ticks_per_ms_ * 5.0 ? 2u :
                                  sample < ticks_per_ms_ * 10.0 ? 3u : 4u;
            ++stats_.durations[category];
        }
        const auto found = history_.find(units[i]);
        if (found == history_.end()) continue;
        auto& history = found->second;
        if (sample > 0.0) {
            const uint64_t interval = frame_ - history.last_completed;
            if (history.last_completed != 0) {
                ++stats_.interval_count;
                stats_.interval_sum += interval;
                stats_.interval_max = std::max(stats_.interval_max, interval);
            }
            if (interval <= kFresh && agrees(sample, history.estimate)) {
                history.consistent = std::min(history.consistent + 1u, kConsistentSamples);
                history.estimate += (sample - history.estimate) * 0.25;
            } else {
                history.consistent = 1;
                history.estimate = sample;
            }
            history.last_completed = frame_;
        }
        const uint64_t pending = frame_ - std::max(history.first_seen, history.last_completed);
        stats_.pending_max = std::max(stats_.pending_max, pending);
    }
    if (history_.empty()) {
        stats_.eligible = static_cast<uint32_t>(std::count_if(units.begin(), units.end(), [](void* unit) {
            return unit != nullptr;
        }));
    }
    return stats_;
}

} // namespace a3perf
