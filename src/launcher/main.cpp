#include "launcher_ui.hpp"

#include "a3perf/injector.hpp"
#include "a3perf/logger.hpp"
#include "a3perf/process_manager.hpp"
#include "a3perf/version.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <d3d11.h>
#include <shellapi.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL fl{};
    const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION, &sd,
        &g_pSwapChain, &g_pd3dDevice, &fl, &g_pd3dDeviceContext);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &sd,
            &g_pSwapChain, &g_pd3dDevice, &fl, &g_pd3dDeviceContext);
    }
    if (FAILED(hr)) return false;
    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return true;
    }
    switch (msg) {
        case WM_SIZE:
            if (g_pd3dDevice != nullptr && wParam != SIZE_MINIMIZED) {
                CleanupRenderTarget();
                g_pSwapChain->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
                CreateRenderTarget();
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

void apply_style() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.GrabRounding = 5.0f;
    style.TabRounding = 5.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.WindowPadding = ImVec2(14.0f, 12.0f);
    style.FramePadding = ImVec2(10.0f, 5.0f);
    style.ItemSpacing = ImVec2(10.0f, 8.0f);

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                = ImVec4(0.92f, 0.96f, 0.93f, 1.00f);
    c[ImGuiCol_TextDisabled]        = ImVec4(0.52f, 0.62f, 0.56f, 1.00f);
    c[ImGuiCol_WindowBg]            = ImVec4(0.04f, 0.05f, 0.05f, 1.00f);
    c[ImGuiCol_ChildBg]             = ImVec4(0.07f, 0.09f, 0.09f, 1.00f);
    c[ImGuiCol_Border]              = ImVec4(0.10f, 0.34f, 0.20f, 0.72f);
    c[ImGuiCol_Separator]           = ImVec4(0.10f, 0.30f, 0.18f, 0.65f);
    c[ImGuiCol_FrameBg]             = ImVec4(0.09f, 0.12f, 0.11f, 1.00f);
    c[ImGuiCol_FrameBgHovered]      = ImVec4(0.12f, 0.20f, 0.15f, 1.00f);
    c[ImGuiCol_FrameBgActive]       = ImVec4(0.12f, 0.28f, 0.18f, 1.00f);
    c[ImGuiCol_Button]              = ImVec4(0.09f, 0.14f, 0.11f, 1.00f);
    c[ImGuiCol_ButtonHovered]       = ImVec4(0.10f, 0.56f, 0.28f, 0.95f);
    c[ImGuiCol_ButtonActive]        = ImVec4(0.10f, 0.90f, 0.44f, 1.00f);
    c[ImGuiCol_Header]              = ImVec4(0.09f, 0.22f, 0.14f, 1.00f);
    c[ImGuiCol_HeaderHovered]       = ImVec4(0.10f, 0.52f, 0.26f, 0.90f);
    c[ImGuiCol_CheckMark]           = ImVec4(0.10f, 0.90f, 0.44f, 1.00f);
    c[ImGuiCol_SliderGrab]          = ImVec4(0.08f, 0.64f, 0.31f, 1.00f);
    c[ImGuiCol_SliderGrabActive]    = ImVec4(0.10f, 0.90f, 0.44f, 1.00f);
    c[ImGuiCol_PlotHistogram]       = ImVec4(0.08f, 0.64f, 0.31f, 1.00f);
    c[ImGuiCol_Tab]                 = ImVec4(0.07f, 0.10f, 0.09f, 1.00f);
    c[ImGuiCol_TabHovered]          = ImVec4(0.10f, 0.50f, 0.26f, 0.95f);
    c[ImGuiCol_TabSelected]         = ImVec4(0.08f, 0.64f, 0.31f, 1.00f);
    c[ImGuiCol_TabSelectedOverline] = ImVec4(0.10f, 0.90f, 0.44f, 1.00f);
}

std::filesystem::path get_exe_dir() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path();
}

bool set_or_insert_launcher_setting(std::string& xml, const std::string& name, const std::string& val) {
    const std::string tag = "<setting name=\"" + name + "\"";
    const size_t pos = xml.find(tag);
    if (pos != std::string::npos) {
        const size_t end_set = xml.find("</setting>", pos);
        if (end_set == std::string::npos) return false;
        const size_t v_open = xml.find("<value>", pos);
        const size_t v_empty = xml.find("<value", pos);
        if (v_open != std::string::npos && v_open < end_set) {
            const size_t v_close = xml.find("</value>", v_open);
            if (v_close != std::string::npos && v_close < end_set) {
                const std::string cur = xml.substr(v_open + 7, v_close - (v_open + 7));
                if (cur == val) return false;
                xml.replace(v_open + 7, v_close - (v_open + 7), val);
                return true;
            }
        } else if (v_empty != std::string::npos && v_empty < end_set) {
            const size_t gt = xml.find("/>", v_empty);
            if (gt != std::string::npos && gt < end_set) {
                xml.replace(v_empty, (gt + 2) - v_empty, "<value>" + val + "</value>");
                return true;
            }
        }
        return false;
    }

    const std::string sec = "<Launcher.Properties.Settings>";
    const size_t sec_pos = xml.find(sec);
    if (sec_pos == std::string::npos) return false;
    const std::string block =
        "\r\n            <setting name=\"" + name + "\" serializeAs=\"String\">\r\n"
        "                <value>" + val + "</value>\r\n"
        "            </setting>";
    xml.insert(sec_pos + sec.size(), block);
    return true;
}

void sync_official_arma3_launcher_multicore() {
    const wchar_t* local_app = _wgetenv(L"LOCALAPPDATA");
    if (!local_app) return;
    const std::filesystem::path bi_dir = std::filesystem::path(local_app) / "Bohemia_Interactive";
    std::error_code ec;
    if (!std::filesystem::exists(bi_dir, ec)) return;

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uint32_t logical_cpus = std::clamp<uint32_t>(
        (si.dwNumberOfProcessors > 0) ? si.dwNumberOfProcessors : 6u, 2u, 16u);
    const std::string cpu_str = std::to_string(logical_cpus);

    for (const auto& entry : std::filesystem::recursive_directory_iterator(bi_dir, ec)) {
        if (ec || !entry.is_regular_file(ec)) continue;
        if (entry.path().filename() != L"user.config") continue;
        const std::wstring full_w = entry.path().wstring();
        if (full_w.find(L"arma3launcher.exe") == std::wstring::npos) continue;

        std::ifstream in(entry.path(), std::ios::binary);
        if (!in.is_open()) continue;
        std::string xml((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        if (xml.find("<Launcher.Properties.Settings>") == std::string::npos) continue;

        bool dirty = false;
        dirty |= set_or_insert_launcher_setting(xml, "EnableHT", "True");
        dirty |= set_or_insert_launcher_setting(xml, "CPUCount", "True");
        dirty |= set_or_insert_launcher_setting(xml, "CPUCountValue", cpu_str);
        dirty |= set_or_insert_launcher_setting(xml, "ExThreads", "True");
        dirty |= set_or_insert_launcher_setting(xml, "ExThreadsValue", "7");
        dirty |= set_or_insert_launcher_setting(xml, "HugePages", "True");
        dirty |= set_or_insert_launcher_setting(xml, "UseBattleEye", "False");

        if (dirty) {
            std::ofstream out(entry.path(), std::ios::binary | std::ios::trunc);
            if (out.is_open()) {
                out.write(xml.data(), static_cast<std::streamsize>(xml.size()));
                out.close();
                a3perf::Logger::instance().info(
                    "LauncherSync",
                    "Arma 3 Official Launcher user.config sincronizado (-enableHT -cpuCount=" +
                    cpu_str + " -exThreads=7 -hugePages -useBE=0)");
            }
        }
    }
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    bool smoke_test = false;
    std::wstring inject_target, inject_dll_path;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--smoke-test") == 0) {
            smoke_test = true;
        } else if (wcscmp(argv[i], L"--inject") == 0 && i + 2 < argc) {
            inject_target = argv[i + 1];
            inject_dll_path = argv[i + 2];
        }
    }
    if (argv) LocalFree(argv);

    const auto exe_dir = get_exe_dir();
    a3perf::Logger::instance().init(exe_dir / "logs" / "a3perf_launcher.log", a3perf::LogLevel::Info);
    a3perf::Logger::instance().info("Launcher",
        smoke_test ? std::string("Starting in smoke-test mode")
                   : std::string("Starting A3Perf Launcher ") + a3perf::kVersionDisplay);
    if (!inject_target.empty()) {
        uint32_t pid = 0;
        try { pid = static_cast<uint32_t>(std::stoul(inject_target)); } catch (...) { pid = 0; }
        if (pid == 0) {
            const auto pids = a3perf::Injector::find_processes_by_name(L"arma3_x64.exe");
            if (!pids.empty()) pid = pids.front();
        }
        if (pid == 0) {
            a3perf::Logger::instance().error("Launcher", "--inject: arma3_x64.exe nao encontrado");
            return 2;
        }
        const auto res = a3perf::Injector::inject_dll(pid, std::filesystem::path(inject_dll_path));
        a3perf::Logger::instance().info("Launcher", res.message);
        return res.ok ? 0 : 3;
    }

    if (!smoke_test) {
        sync_official_arma3_launcher_multicore();
    }

    WNDCLASSEXW wc{sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, hInstance,
                   nullptr, nullptr, nullptr, nullptr, L"A3PerfLauncherClass", nullptr};
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"A3Perf - Arma 3 Multi-Core Control & Launcher",
        WS_OVERLAPPEDWINDOW, 120, 120, 860, 620, nullptr, nullptr, wc.hInstance, nullptr);

    if (!hwnd || !CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    if (!smoke_test) {
        ShowWindow(hwnd, nCmdShow);
        UpdateWindow(hwnd);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    apply_style();

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    a3perf::ProcessManager proc_mgr;
    const auto mod_dir = std::filesystem::exists(exe_dir / "@a3perf")
        ? (exe_dir / "@a3perf")
        : (exe_dir.parent_path() / "dist" / "@a3perf");
    const auto runtime_dir = exe_dir / "runtime";

    const auto cfg_path = std::filesystem::exists(mod_dir)
        ? (mod_dir / "a3perf_config.json")
        : (exe_dir / "a3perf_config.json");
    a3perf::LauncherUI ui;
    ui.init(cfg_path);
    ui.set_callbacks({
        [&](const a3perf::A3PerfConfig& cfg) {
            proc_mgr.launch_hcs_for_host_lan(cfg, mod_dir, runtime_dir);
        },
        [&](const a3perf::A3PerfConfig& cfg) {
            sync_official_arma3_launcher_multicore();
            const auto existing_pids = a3perf::Injector::find_processes_by_name(L"arma3_x64.exe");
            for (uint32_t pid : existing_pids) {
                HANDLE hp = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
                if (hp) {
                    TerminateProcess(hp, 0);
                    WaitForSingleObject(hp, 3000);
                    CloseHandle(hp);
                }
            }
            proc_mgr.launch_single_client(cfg, mod_dir);
        },
        [&]() {
            proc_mgr.stop_all();
        },
        [&]() -> bool {
            return proc_mgr.is_any_running();
        },
        [&]() -> std::string {
            return proc_mgr.status_summary();
        },
        [&](const a3perf::A3PerfConfig& cfg) -> std::string {
            const auto pids = a3perf::Injector::find_processes_by_name(L"arma3_x64.exe");
            if (pids.empty()) {
                return "Arma 3 (arma3_x64.exe) nao encontrado. Abra o jogo sem BattlEye primeiro.";
            }
            const auto dll_path = std::filesystem::exists(mod_dir / "intercept" / "a3perf_x64.dll")
                ? (mod_dir / "intercept" / "a3perf_x64.dll")
                : (exe_dir / "a3perf_x64.dll");
            const auto res = a3perf::Injector::inject_dll(pids.front(), dll_path);
            if (res.ok) {
                a3perf::Injector::apply_process_tuning(pids.front(), cfg.pod.pin_client_to_ccx0 != 0);
            }
            return res.message;
        }
    });

    bool done = false;
    int frames = 0;
    const float clear_color[4] = {0.04f, 0.05f, 0.05f, 1.0f};

    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        ui.tick();

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ui.render();

        ImGui::Render();
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_pSwapChain->Present(smoke_test ? 0 : 1, 0);

        ++frames;
        if (smoke_test && frames >= 5) {
            done = true;
        }
    }

    ui.shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    a3perf::Logger::instance().info("Launcher", "Clean shutdown complete");
    a3perf::Logger::instance().shutdown();
    return 0;
}
