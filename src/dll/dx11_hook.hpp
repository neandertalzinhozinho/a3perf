#pragma once

#include <cstdint>

namespace a3perf {

class Dx11Hook {
public:
    static Dx11Hook& instance();

    // Installs MinHook hooks on IDXGISwapChain::Present & ResizeBuffers.
    bool install();
    void uninstall();

    bool is_installed() const noexcept;
    uint64_t present_count() const noexcept;

private:
    Dx11Hook() = default;
    ~Dx11Hook();
};

} // namespace a3perf
