#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>

namespace a3perf {
HMODULE g_dll_module = nullptr;
std::atomic<bool> g_dll_shutting_down{false};
} // namespace a3perf

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    switch (ul_reason_for_call) {
        case DLL_PROCESS_ATTACH:
            a3perf::g_dll_module = hModule;
            DisableThreadLibraryCalls(hModule);
            break;
        case DLL_PROCESS_DETACH:
            a3perf::g_dll_shutting_down.store(true, std::memory_order_release);
            break;
        default:
            break;
    }
    return TRUE;
}
