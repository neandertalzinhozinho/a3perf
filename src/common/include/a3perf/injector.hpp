#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace a3perf {

struct InjectResult {
    bool ok = false;
    uint32_t pid = 0;
    uint32_t win32_error = 0;
    std::string message;
};

class Injector {
public:
    // Finds all running PIDs matching an executable filename (case-insensitive, e.g. L"arma3_x64.exe").
    static std::vector<uint32_t> find_processes_by_name(const std::wstring& exe_name);

    // Returns true if the target process currently has a module matching module_name loaded.
    static bool is_module_loaded(uint32_t pid, const std::wstring& module_name);

    // Injects dll_path into target PID via VirtualAllocEx + WriteProcessMemory + CreateRemoteThread(LoadLibraryW).
    static InjectResult inject_dll(uint32_t pid, const std::filesystem::path& dll_path);

    // Applies process priority and optional CCX0 affinity to an already-running Arma 3 process.
    static bool apply_process_tuning(uint32_t pid, bool pin_to_ccx0);
};

} // namespace a3perf
