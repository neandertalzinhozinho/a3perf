#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>
#include <cwctype>
#include <filesystem>
#include <string>

namespace a3perf {

HMODULE g_dll_module = nullptr;
std::atomic<bool> g_dll_shutting_down{false};

void start_standalone_runtime();
void stop_standalone_runtime();

namespace {
bool is_arma3_host_process() {
    wchar_t exe_buf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe_buf, MAX_PATH) == 0) return false;
    std::wstring name = std::filesystem::path(exe_buf).filename().wstring();
    for (auto& ch : name) ch = static_cast<wchar_t>(std::towlower(ch));
    return name == L"arma3_x64.exe" || name == L"arma3server_x64.exe";
}

DWORD WINAPI bootstrap_thread_proc(LPVOID) {
    // Small delay so DllMain loader lock is fully released before DX11/MinHook init
    Sleep(150);
    if (!g_dll_shutting_down.load(std::memory_order_acquire)) {
        start_standalone_runtime();
    }
    return 0;
}
} // namespace

} // namespace a3perf

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    switch (ul_reason_for_call) {
        case DLL_PROCESS_ATTACH:
            a3perf::g_dll_module = hModule;
            DisableThreadLibraryCalls(hModule);
            if (a3perf::is_arma3_host_process()) {
                HANDLE hThread = CreateThread(nullptr, 0, a3perf::bootstrap_thread_proc, nullptr, 0, nullptr);
                if (hThread) CloseHandle(hThread);
            }
            break;
        case DLL_PROCESS_DETACH:
            a3perf::g_dll_shutting_down.store(true, std::memory_order_release);
            a3perf::stop_standalone_runtime();
            break;
        default:
            break;
    }
    return TRUE;
}
