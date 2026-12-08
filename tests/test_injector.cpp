#include "a3perf/injector.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main(int argc, char** argv) {
    using namespace a3perf;

    if (argc == 2 && std::strcmp(argv[1], "--dummy-target") == 0) {
        std::this_thread::sleep_for(std::chrono::seconds(15));
        return 0;
    }

    wchar_t self_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self_buf, MAX_PATH);
    const auto bin_dir = std::filesystem::path(self_buf).parent_path();
    const auto dll_path = bin_dir / "a3perf_x64.dll";

    // Spawn a real separate target process
    std::wstring cmd = L"\"" + std::wstring(self_buf) + L"\" --dummy-target";
    std::vector<wchar_t> cmd_mut(cmd.begin(), cmd.end());
    cmd_mut.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return fail("Failed to spawn dummy target process");
    }

    // Give target process 100ms to finish CRT init
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    const auto res = Injector::inject_dll(pi.dwProcessId, dll_path);
    std::printf("[INFO] InjectResult: ok=%d msg=%s\n", res.ok ? 1 : 0, res.message.c_str());

    const bool loaded = Injector::is_module_loaded(pi.dwProcessId, L"a3perf_x64.dll");
    const bool tuned = Injector::apply_process_tuning(pi.dwProcessId, false);

    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 2000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (!res.ok || !loaded) {
        return fail("DLL injection failed or module not found in remote process");
    }
    if (!tuned) {
        return fail("apply_process_tuning failed on target process");
    }

    std::printf("[PASS] External DLL Injector end-to-end test passed!\n");
    return 0;
}
