#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace a3perf {

// Computes the exact per-unit remaining time budget (seconds) passed in XMM1
// to AiBrain::UpdateSensors (sub_1415B24E0(void* brain, float budget_sec)).
// Ensures XMM1 is always bounded in [0.00025f, budget_sec] so internal
// hysteresis (2*dt + rem*200 > 1.0) never explodes from uninitialized registers.
inline bool compute_usens_unit_budget_sec(float budget_sec,
                                          float priority,
                                          float elapsed_sec,
                                          uint32_t dispatch_order,
                                          float* out_unit_budget_sec) noexcept {
    if (!out_unit_budget_sec || !std::isfinite(budget_sec) || budget_sec <= 0.0f) {
        if (out_unit_budget_sec) *out_unit_budget_sec = 0.0f;
        return false;
    }
    const float safe_elapsed = (std::isfinite(elapsed_sec) && elapsed_sec > 0.0f) ? elapsed_sec : 0.0f;
    const float clamped_prio = std::isfinite(priority) ? std::clamp(priority, 0.0f, 1.0f) : 0.0f;
    const float rem_wall = budget_sec - safe_elapsed;
    const float rem_curve = budget_sec - (1.0f - clamped_prio * 0.70f) * safe_elapsed;
    const bool within_budget = (rem_wall > 0.0f) && (rem_curve > 0.0f);
    if (dispatch_order < 8u || within_budget) {
        const float raw_rem = std::min(rem_wall, rem_curve);
        const float min_floor = std::min(0.00025f, budget_sec);
        *out_unit_budget_sec = std::clamp(raw_rem, min_floor, budget_sec);
        return true;
    }
    *out_unit_budget_sec = 0.0f;
    return false;
}

// The engine's task owns its reference. The callback receives a borrowed
// unit, with no ownership transfer to the A3Perf traversal.
enum class UsensLifetime { CallbackOnly, ThroughBatchJoin };
inline constexpr auto kUsensNativeLifetime = UsensLifetime::CallbackOnly;

// Capture belongs to one traversal. Nested native calls temporarily detach
// the outer queue. Storing a borrowed pointer does not extend its lifetime.
class UsensCaptureScope {
    inline static thread_local std::vector<void*>* current_ = nullptr;
    std::vector<void*>* previous_;
public:
    explicit UsensCaptureScope(std::vector<void*>* queue, UsensLifetime lifetime) noexcept
        : previous_(current_) {
        current_ = lifetime == UsensLifetime::ThroughBatchJoin ? queue : nullptr;
    }
    ~UsensCaptureScope() { current_ = previous_; }
    UsensCaptureScope(const UsensCaptureScope&) = delete;
    UsensCaptureScope& operator=(const UsensCaptureScope&) = delete;
    static bool active() noexcept { return current_ != nullptr; }
    static bool capture(void* unit) {
        if (!current_ || !unit) return false;
        current_->push_back(unit);
        return true;
    }
};

class UsensUnitState {
public:
    enum Status : uint8_t { Pending = 0, Completed = 1, Fault = 2, Skipped = 3, Running = 4 };
    bool claim() noexcept {
        auto expected = Pending;
        return state_.compare_exchange_strong(expected, Running, std::memory_order_acq_rel);
    }
    bool finish(Status result) noexcept {
        if (result != Completed && result != Fault && result != Skipped) return false;
        auto expected = Running;
        return state_.compare_exchange_strong(expected, result, std::memory_order_release);
    }
    Status status() const noexcept { return state_.load(std::memory_order_acquire); }
private:
    std::atomic<Status> state_{Pending};
};

struct UsensBatchAudit {
    unsigned pending{}, running{}, completed{}, skipped{}, faults{};
    explicit UsensBatchAudit(std::span<const UsensUnitState> units) noexcept {
        for (const auto& unit : units) {
            switch (unit.status()) {
                case UsensUnitState::Pending: ++pending; break;
                case UsensUnitState::Running: ++running; break;
                case UsensUnitState::Completed: ++completed; break;
                case UsensUnitState::Skipped: ++skipped; break;
                case UsensUnitState::Fault: ++faults; break;
            }
        }
    }
    bool publishable(unsigned rejected, unsigned ran, unsigned expired, unsigned errors) const noexcept {
        return !rejected && !pending && !running && !faults && !errors &&
               completed + skipped > 0 && completed == ran && skipped == expired;
    }
};

// Two allocator failures with EXP-1 active. Runtime settings cannot release
// this quarantine. Revisit only after proving exclusive ownership of writes.
inline constexpr bool kUsensTransplantQuarantined = true;

constexpr bool allow_usens_transplant(bool enabled, bool requested, bool native_ready,
                                      bool tripped, bool bypass, bool quarantined,
                                      UsensLifetime lifetime) noexcept {
    return lifetime == UsensLifetime::ThroughBatchJoin && !quarantined && enabled &&
           requested && native_ready && !tripped && !bypass;
}

class UsensSchedule {
public:
    // Validate the original capture before rotation. A unique index does not
    // imply a unique unit, and distinct units can still share engine state.
    static bool distinct_capture(std::span<void* const> units) noexcept;
    struct Frame {
        uint32_t eligible = 0;
        uint32_t predictable = 0;
        uint32_t expensive_promoted = 0;
        uint32_t overdue_promoted = 0;
        uint32_t completed = 0;
        uint32_t interval_count = 0;
        uint64_t interval_sum = 0;
        uint64_t interval_max = 0;
        uint64_t pending_max = 0;
        // Successful durations: <0.5, 0.5–<2, 2–<5, 5–<10, >=10 ms.
        std::array<uint32_t, 5> durations{};
    };

    // Input order is round-robin. Zero duration denotes no successful timing.
    bool begin(void* world, std::span<void*> units, double ticks_per_ms);
    Frame finish(std::span<void* const> units, std::span<const uint64_t> durations);
    void reset() noexcept;

    // Non-owners only signal. Only the exclusive batch owner touches history.
    void request_reset() noexcept { reset_pending_.store(true, std::memory_order_release); }
    bool apply_pending_reset() noexcept {
        if (!reset_pending_.exchange(false, std::memory_order_acq_rel)) return false;
        reset();
        return true;
    }

private:
    std::atomic<bool> reset_pending_{false};
    struct History {
        uint64_t seen = 0;
        uint64_t first_seen = 0;
        uint64_t last_completed = 0;
        double estimate = 0.0;
        uint32_t consistent = 0;
    };

    std::unordered_map<void*, History> history_;
    void* world_ = nullptr;
    uint64_t frame_ = 0;
    double ticks_per_ms_ = 0.0;
    Frame stats_;
};

} // namespace a3perf
