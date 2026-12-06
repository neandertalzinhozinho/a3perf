#pragma once

#include "a3perf/job_system.hpp"
#include "a3perf/types.hpp"

#include <functional>

namespace a3perf {

struct SqfOffloadContext {
    WorkerPool* workers = nullptr;
    std::function<FrameTelemetry()> get_telemetry;
    std::function<float()> get_cpu_total_pct;
    std::function<void(PresetId)> apply_preset;
};

class SqfOffloadBridge {
public:
    static SqfOffloadBridge& instance();

    // Must be called during intercept::pre_start() so commands are available in mission SQF.
    void register_commands(SqfOffloadContext ctx);
    void unregister_commands();

private:
    SqfOffloadBridge() = default;
};

} // namespace a3perf
