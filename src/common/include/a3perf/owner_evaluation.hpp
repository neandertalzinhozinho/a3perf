#pragma once
#include "a3perf/job_system.hpp"
#include <memory>
#include <stdexcept>

namespace a3perf {

// Owner thread only. Workers get an isolated engine generation and value inputs.
// The completion closure (including game handles) never enters the pool.
template<class Engine, class Result>
class OwnerEvaluation {
    std::shared_ptr<Engine> engine_ = std::make_shared<Engine>();
    std::shared_ptr<int> epoch_ = std::make_shared<int>(0);
    std::future<Result> result_;
    std::function<void(Result)> apply_;
public:
    Engine& engine() noexcept { return *engine_; }
    bool pending() const noexcept { return result_.valid(); }
    std::weak_ptr<int> epoch() const noexcept { return epoch_; }
    void reset() {
        epoch_ = std::make_shared<int>(0);
        result_ = {};
        apply_ = {};
        engine_ = std::make_shared<Engine>();
    }
    template<class Compute>
    void start(WorkerPool& pool, Compute compute, std::function<void(Result)> apply) {
        if (pending()) throw std::logic_error("evaluation already pending");
        result_ = pool.submit([engine = engine_, compute = std::move(compute)]() mutable {
            return compute(*engine);
        });
        apply_ = std::move(apply);
    }
    void poll() {
        if (!pending() || result_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto apply = std::move(apply_);
        auto ready = std::move(result_);
        apply(ready.get());
    }
};
}
