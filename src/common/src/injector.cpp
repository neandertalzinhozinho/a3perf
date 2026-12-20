#include "a3perf/injector.hpp"

#include "a3perf/cpu_topology.hpp"
#include "a3perf/logger.hpp"
#include "a3perf/process_manager.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <TlHelp32.h>

#include <cwctype>

namespace a3perf {

namespace {
bool iequals_w(const wchar_t* a, const std::wstring& b) {
    if (!a) return false;
    size_t i = 0;
    while (a[i] != L'\0' && i < b.size()) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
        ++i;
    }
    return a[i] == L'\0' && i == b.size();
}
} // namespace

std::vector<uint32_t> Injector::find_processes_by_name(const std::wstring& exe_name) {
    std::vector<uint32_t> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (iequals_w(pe.szExeFile, exe_name)) {
                pids.push_back(pe.th32ProcessID);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

bool Injector::is_module_loaded(uint32_t pid, const std::wstring& module_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;

    bool found = false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        do {
            if (iequals_w(me.szModule, module_name)) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

InjectResult Injector::inject_dll(uint32_t pid, const std::filesystem::path& dll_path) {
    InjectResult res{};
    res.pid = pid;

    std::error_code ec;
    const auto abs_path = std::filesystem::absolute(dll_path, ec);
    if (ec || !std::filesystem::exists(abs_path)) {
        res.message = "DLL nao encontrada: " + abs_path.string();
        return res;
    }

    if (is_module_loaded(pid, abs_path.filename().wstring())) {
        res.ok = true;
        res.message = "DLL ja estava carregada no processo.";
        return res;
    }

    const DWORD access =
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;
    HANDLE hProc = OpenProcess(access, FALSE, pid);
    if (!hProc) {
        res.win32_error = GetLastError();
        res.message = "OpenProcess falhou (err=" + std::to_string(res.win32_error) +
                      "). Verifique se o BattlEye esta desativado ou execute como Admin.";
        Logger::instance().error("Injector", res.message);
        return res;
    }

    const std::wstring wpath = abs_path.wstring();
    const SIZE_T bytes = (wpath.size() + 1) * sizeof(wchar_t);

    void* remote_mem = VirtualAllocEx(hProc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote_mem) {
        res.win32_error = GetLastError();
        res.message = "VirtualAllocEx falhou (err=" + std::to_string(res.win32_error) + ")";
        CloseHandle(hProc);
        Logger::instance().error("Injector", res.message);
        return res;
    }

    if (!WriteProcessMemory(hProc, remote_mem, wpath.c_str(), bytes, nullptr)) {
        res.win32_error = GetLastError();
        res.message = "WriteProcessMemory falhou (err=" + std::to_string(res.win32_error) + ")";
        VirtualFreeEx(hProc, remote_mem, 0, MEM_RELEASE);
        CloseHandle(hProc);
        Logger::instance().error("Injector", res.message);
        return res;
    }

    HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
    auto load_lib_addr = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(hKernel32, "LoadLibraryW"));

    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, load_lib_addr, remote_mem, 0, nullptr);
    if (!hThread) {
        res.win32_error = GetLastError();
        res.message = "CreateRemoteThread falhou (err=" + std::to_string(res.win32_error) + ")";
        VirtualFreeEx(hProc, remote_mem, 0, MEM_RELEASE);
        CloseHandle(hProc);
        Logger::instance().error("Injector", res.message);
        return res;
    }

    const DWORD wait_rc = WaitForSingleObject(hThread, 10000);
    DWORD exit_code = 0;
    GetExitCodeThread(hThread, &exit_code);
    CloseHandle(hThread);
    VirtualFreeEx(hProc, remote_mem, 0, MEM_RELEASE);
    CloseHandle(hProc);

    if (wait_rc != WAIT_OBJECT_0) {
        res.message = "Timeout aguardando LoadLibraryW no processo alvo.";
        Logger::instance().error("Injector", res.message);
        return res;
    }

    // On x64, GetExitCodeThread returns the low 32 bits of HMODULE; verify via module snapshot!
    if (!is_module_loaded(pid, abs_path.filename().wstring())) {
        res.message = "LoadLibraryW retornou sem carregar a DLL (verifique dependencias/BattlEye).";
        Logger::instance().error("Injector", res.message);
        return res;
    }

    res.ok = true;
    res.message = "a3perf_x64.dll injetada com sucesso no PID " + std::to_string(pid) + "!";
    Logger::instance().info("Injector", res.message);
    return res;
}

bool Injector::apply_process_tuning(uint32_t pid, bool pin_to_ccx0) {
    HANDLE hProc = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    const auto topo = detect_host_cpu_topology();
    const auto uplan = compute_universal_affinity_plan(topo);

    SetPriorityClass(hProc, HIGH_PRIORITY_CLASS);
    if (pin_to_ccx0 && uplan.isolation_supported && uplan.client_primary_mask != 0) {
        DWORD_PTR proc_m = 0, sys_m = 0;
        if (GetProcessAffinityMask(hProc, &proc_m, &sys_m)) {
            const DWORD_PTR clamped = static_cast<DWORD_PTR>(uplan.client_primary_mask) & sys_m;
            if (clamped != 0) {
                SetProcessAffinityMask(hProc, clamped);
            }
        }
    }
    CloseHandle(hProc);
    return true;
}

} // namespace a3perf
