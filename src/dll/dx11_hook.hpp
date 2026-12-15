#pragma once

#include <cstdint>

namespace a3perf {

struct Dx11FrameStats {
    float last_ms = 0.0f;
    float avg_ms = 0.0f;
    float p95_ms = 0.0f;
    float fps = 0.0f;
    float present_wait_ms = 0.0f;
    uint64_t frames = 0;
};

class Dx11Hook {
public:
    static Dx11Hook& instance();

    // Installs MinHook hooks on IDXGISwapChain::Present & ResizeBuffers.
    bool install();
    void uninstall();

    bool is_installed() const noexcept;
    uint64_t present_count() const noexcept;
    uint32_t present_thread_id() const noexcept;
    float present_wait_ms() const noexcept;
    Dx11FrameStats frame_stats() const noexcept;

private:
    Dx11Hook() = default;
    ~Dx11Hook();
};

} // namespace a3perf
