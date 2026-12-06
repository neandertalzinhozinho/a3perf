#include "a3perf/config.hpp"
#include "a3perf/ipc.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <d3d11.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main() {
    using namespace a3perf;

    const std::wstring ipc_name = L"Local\\A3Perf_Phase3Harness_" + std::to_wstring(GetCurrentProcessId());
    IpcChannel observer_ipc;
    if (!observer_ipc.open_or_create(ipc_name)) {
        return fail("Failed to open observer IPC channel");
    }

    // Locate sibling binaries in build dir
    wchar_t self_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self_buf, MAX_PATH);
    const auto bin_dir = std::filesystem::path(self_buf).parent_path();
    const auto dll_path = bin_dir / "a3perf_x64.dll";
    const auto launcher_path = bin_dir / "a3perf_launcher.exe";

    // 1. Load a3perf_x64.dll and install DX11 Present/ResizeBuffers MinHook hooks
    HMODULE mod = LoadLibraryW(dll_path.c_str());
    if (!mod) return fail("Failed to LoadLibrary(a3perf_x64.dll)");

    using InstallFn = bool(__cdecl*)(const wchar_t*);
    using UninstallFn = void(__cdecl*)();
    using SetVisibleFn = void(__cdecl*)(bool);
    using PresentCountFn = uint64_t(__cdecl*)();
    using ApplyPresetFn = void(__cdecl*)(uint8_t);

    auto fn_install = reinterpret_cast<InstallFn>(GetProcAddress(mod, "a3perf_dx11_install_hook"));
    auto fn_uninstall = reinterpret_cast<UninstallFn>(GetProcAddress(mod, "a3perf_dx11_uninstall_hook"));
    auto fn_visible = reinterpret_cast<SetVisibleFn>(GetProcAddress(mod, "a3perf_overlay_set_visible"));
    auto fn_count = reinterpret_cast<PresentCountFn>(GetProcAddress(mod, "a3perf_dx11_present_count"));
    auto fn_preset = reinterpret_cast<ApplyPresetFn>(GetProcAddress(mod, "a3perf_overlay_apply_preset"));

    if (!fn_install || !fn_uninstall || !fn_visible || !fn_count || !fn_preset) {
        FreeLibrary(mod);
        return fail("Missing DX11 hook test exports in a3perf_x64.dll");
    }

    if (!fn_install(ipc_name.c_str())) {
        FreeLibrary(mod);
        return fail("a3perf_dx11_install_hook returned false");
    }

    // 2. Create real Win32 + DX11 SwapChain (simulating Arma 3's DX11 renderer)
    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr),
                   nullptr, nullptr, nullptr, nullptr, L"A3PerfDX11HarnessWnd", nullptr};
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"A3Perf DX11 Harness",
                                WS_OVERLAPPEDWINDOW, 50, 50, 640, 480,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        fn_uninstall();
        FreeLibrary(mod);
        return fail("Failed to create harness HWND");
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = 640;
    sd.BufferDesc.Height = 480;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    }
    if (FAILED(hr) || !sc) {
        DestroyWindow(hwnd);
        fn_uninstall();
        FreeLibrary(mod);
        return fail("Failed to create DX11 SwapChain in harness");
    }

    // Render 5 frames hidden, then 10 frames with ImGui Overlay visible, then ResizeBuffers, then 5 more frames
    for (int i = 0; i < 5; ++i) sc->Present(0, 0);

    fn_visible(true);
    for (int i = 0; i < 10; ++i) sc->Present(0, 0);

    // Trigger ResizeBuffers to verify RTV release & recreation
    hr = sc->ResizeBuffers(0, 800, 600, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        sc->Release(); ctx->Release(); dev->Release();
        DestroyWindow(hwnd);
        fn_uninstall();
        FreeLibrary(mod);
        return fail("ResizeBuffers failed while DX11 hook active");
    }
    for (int i = 0; i < 5; ++i) sc->Present(0, 0);

    const uint64_t presents = fn_count();
    std::printf("[INFO] DX11 Present hook intercepted %llu frames (including visible ImGui + ResizeBuffers)\n",
                static_cast<unsigned long long>(presents));
    if (presents < 20) {
        return fail("Expected at least 20 intercepted Present calls");
    }

    // 3. Apply preset via Overlay UI and verify IPC observer immediately receives it
    fn_preset(static_cast<uint8_t>(PresetId::MaxFps));
    const auto synced = observer_ipc.read_config_latest();
    if (synced.preset != static_cast<uint8_t>(PresetId::MaxFps)) {
        return fail("Overlay preset change did not propagate over IPC");
    }
    std::printf("[INFO] Overlay -> IPC preset sync verified (Preset=MaxFPS, target_fps=%.0f)\n",
                synced.target_fps);

    // 4. Clean hook removal & DX11 teardown
    fn_uninstall();
    sc->Release();
    ctx->Release();
    dev->Release();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    FreeLibrary(mod);

    // 5. Launch a3perf_launcher.exe --smoke-test and verify clean DX11 render + exit
    std::wstring cmd = L"\"" + launcher_path.wstring() + L"\" --smoke-test";
    std::vector<wchar_t> cmd_mut(cmd.begin(), cmd.end());
    cmd_mut.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return fail("Failed to start a3perf_launcher.exe --smoke-test");
    }
    const DWORD wr = WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 999;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (wr != WAIT_OBJECT_0 || code != 0) {
        std::fprintf(stderr, "[FAIL] a3perf_launcher.exe --smoke-test failed (wait=%lu, exit=%lu)\n",
                     static_cast<unsigned long>(wr), static_cast<unsigned long>(code));
        return 1;
    }

    std::printf("[PASS] Phase 3 DX11 Overlay Hook + ImGui + IPC + Launcher smoke test passed!\n");
    return 0;
}
