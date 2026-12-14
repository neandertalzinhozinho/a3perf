#pragma once
#include <cstdint>

namespace a3perf {
// Per-thread wall time. An outer wait can execute jobs which themselves wait.
// Only the outer interval is charged to the presentation thread.
class PresentWaitTimer {
    bool active_ = false;
    uint64_t ticks_ = 0;
public:
    class Scope {
        PresentWaitTimer& timer_;
        bool outer_;
    public:
        Scope(PresentWaitTimer& timer, uint32_t target, uint32_t current) noexcept
            : timer_(timer), outer_(target && target == current && !timer.active_) {
            if (outer_) timer_.active_ = true;
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        ~Scope() { if (outer_) timer_.active_ = false; }
        explicit operator bool() const noexcept { return outer_; }
        void finish(int64_t start, int64_t end) noexcept {
            if (!outer_) return;
            if (start >= 0 && end > start) timer_.ticks_ += static_cast<uint64_t>(end - start);
            timer_.active_ = false;
            outer_ = false;
        }
    };
    uint64_t drain() noexcept {
        auto ticks = ticks_;
        ticks_ = 0;
        return ticks;
    }
};
}
