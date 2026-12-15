#include "dx11_hook.hpp"
#include "overlay_ui.hpp"
#include "rv4_engine_hooks.hpp"

#include "a3perf/cpu_telemetry.hpp"
#include "a3perf/logger.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <MinHook.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <atomic>
#include <mutex>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace a3perf {

namespace {

using PresentFn = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

PresentFn g_orig_present = nullptr;
ResizeBuffersFn g_orig_resize_buffers = nullptr;
void* g_target_present = nullptr;
void* g_target_resize = nullptr;

std::mutex g_dx_mutex;
std::mutex g_ft_mutex;
FrameTimeTracker g_present_tracker;
std::atomic<bool> g_installed{false};
std::atomic<bool> g_imgui_ready{false};
std::atomic<uint64_t> g_present_count{0};
std::atomic<uint32_t> g_present_tid{0};
std::atomic<float> g_present_wait_ema_ms{0.0f};

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
HWND g_hwnd = nullptr;
WNDPROC g_orig_wndproc = nullptr;

void release_rtv() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

void create_rtv(IDXGISwapChain* swap_chain) {
    release_rtv();
    if (!g_device || !swap_chain) return;
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer) {
        g_device->CreateRenderTargetView(back_buffer, nullptr, &g_rtv);
        back_buffer->Release();
    }
}

LRESULT CALLBACK hooked_wndproc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYUP && wParam == OverlayUI::instance().hotkey_vk()) {
        OverlayUI::instance().toggle_visible();
        return 0;
    }

    if (OverlayUI::instance().is_visible() && g_imgui_ready.load(std::memory_order_acquire)) {
        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
            return 1;
        }
        ImGuiIO& io = ImGui::GetIO();
        if (io.WantCaptureMouse &&
            (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST)) {
            return 1;
        }
        if (io.WantCaptureKeyboard &&
            (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR)) {
            return 1;
        }
    }

    return CallWindowProcW(g_orig_wndproc, hWnd, msg, wParam, lParam);
}

void init_imgui_from_swapchain(IDXGISwapChain* swap_chain) {
    if (g_imgui_ready.load(std::memory_order_acquire)) return;

    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swap_chain->GetDesc(&desc))) return;
    if (FAILED(swap_chain->GetDevice(IID_PPV_ARGS(&g_device))) || !g_device) return;

    g_device->GetImmediateContext(&g_context);
    g_hwnd = desc.OutputWindow;
    create_rtv(swap_chain);

    // Reduce DXGI frame queue latency to 1 for tighter frame pacing during bursts
    IDXGIDevice1* dxgi_dev1 = nullptr;
    if (SUCCEEDED(g_device->QueryInterface(IID_PPV_ARGS(&dxgi_dev1))) && dxgi_dev1) {
        dxgi_dev1->SetMaximumFrameLatency(1);
        dxgi_dev1->Release();
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // Don't clutter game directory with imgui.ini

    OverlayUI::apply_tactical_style();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    if (g_hwnd && !g_orig_wndproc) {
        g_orig_wndproc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hooked_wndproc)));
    }

    g_imgui_ready.store(true, std::memory_order_release);
    Logger::instance().info("DX11", "Overlay Dear ImGui initialized on game SwapChain");
}

HRESULT __stdcall hooked_present(IDXGISwapChain* swap_chain, UINT sync_interval, UINT flags) {
    g_present_count.fetch_add(1, std::memory_order_relaxed);
    const uint32_t cur_tid = GetCurrentThreadId();
    g_present_tid.store(cur_tid, std::memory_order_relaxed);
    float last_ms = 0.0f;
    float avg_ms = 0.0f;
    {
        std::lock_guard<std::mutex> ft_lk(g_ft_mutex);
        g_present_tracker.tick();
        last_ms = g_present_tracker.last_ms();
        avg_ms = g_present_tracker.avg_ms();
    }

    Rv4EngineHooks::instance().on_present_frame(last_ms, avg_ms, cur_tid);

    if (g_installed.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(g_dx_mutex);
        if (!g_imgui_ready.load(std::memory_order_acquire)) {
            init_imgui_from_swapchain(swap_chain);
        }
        if (g_imgui_ready.load(std::memory_order_acquire)) {
            if (!g_rtv) {
                create_rtv(swap_chain);
            }
            const auto rv4_tel = Rv4EngineHooks::instance().snapshot_telemetry();
            const bool bench_hud = (rv4_tel.bench_phase == BenchmarkPhase::BaselineOff ||
                                    rv4_tel.bench_phase == BenchmarkPhase::ActiveOn);
            const bool menu_open = OverlayUI::instance().is_visible();

            if ((menu_open || bench_hud) && g_rtv && g_context) {
                ImGui_ImplDX11_NewFrame();
                ImGui_ImplWin32_NewFrame();
                ImGui::NewFrame();

                ImGui::GetIO().MouseDrawCursor = menu_open;
                if (menu_open) {
                    OverlayUI::instance().render_imgui();
                }
                if (bench_hud && !menu_open) {
                    ImGui::SetNextWindowPos(ImVec2(18.0f, 18.0f), ImGuiCond_Always);
                    ImGui::SetNextWindowBgAlpha(0.82f);
                    constexpr ImGuiWindowFlags hud_flags =
                        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
                    if (ImGui::Begin("##A3PerfBenchHUD", nullptr, hud_flags)) {
                        if (rv4_tel.bench_phase == BenchmarkPhase::BaselineOff) {
                            ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.25f, 1.0f),
                                "[A3Perf Benchmark A/B] Fase 1/2 (STOCK OFF): %.1fs restantes  |  %.1f FPS",
                                rv4_tel.bench_phase_remaining_s,
                                (avg_ms > 0.1f) ? (1000.0f / avg_ms) : 0.0f);
                        } else {
                            ImGui::TextColored(ImVec4(0.30f, 0.95f, 0.45f, 1.0f),
                                "[A3Perf Benchmark A/B] Fase 2/2 (A3PERF ON): %.1fs restantes  |  %.1f FPS (OFF=%.1f FPS)",
                                rv4_tel.bench_phase_remaining_s,
                                (avg_ms > 0.1f) ? (1000.0f / avg_ms) : 0.0f,
                                rv4_tel.bench_off_avg_fps);
                        }
                    }
                    ImGui::End();
                }

                ImGui::Render();
                g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            } else if (g_imgui_ready.load(std::memory_order_acquire)) {
                ImGui::GetIO().MouseDrawCursor = false;
            }
        }
    }

    static const double s_qpc_to_ms = []() {
        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        return (freq.QuadPart > 0) ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    }();
    LARGE_INTEGER pw0{}, pw1{};
    QueryPerformanceCounter(&pw0);
    const HRESULT hr = g_orig_present(swap_chain, sync_interval, flags);
    QueryPerformanceCounter(&pw1);
    if (pw1.QuadPart > pw0.QuadPart && s_qpc_to_ms > 0.0) {
        const float pw_ms = static_cast<float>(static_cast<double>(pw1.QuadPart - pw0.QuadPart) * s_qpc_to_ms);
        const float prev = g_present_wait_ema_ms.load(std::memory_order_relaxed);
        const float next = (prev <= 0.0001f) ? pw_ms : (prev * 0.85f + pw_ms * 0.15f);
        g_present_wait_ema_ms.store(next, std::memory_order_relaxed);
    }
    return hr;
}

HRESULT __stdcall hooked_resize_buffers(
    IDXGISwapChain* swap_chain, UINT buffer_count, UINT width, UINT height, DXGI_FORMAT new_format, UINT flags) {
    {
        std::lock_guard<std::mutex> lk(g_dx_mutex);
        release_rtv();
    }
    return g_orig_resize_buffers(swap_chain, buffer_count, width, height, new_format, flags);
}

bool resolve_dxgi_vtable(void*& out_present, void*& out_resize) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"A3PerfDummyDX11Class";
    RegisterClassExW(&wc);

    HWND dummy_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
        0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummy_hwnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummy_hwnd;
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

    bool ok = false;
    if (SUCCEEDED(hr) && sc) {
        void** vtable = *reinterpret_cast<void***>(sc);
        out_present = vtable[8];
        out_resize = vtable[13];
        ok = (out_present != nullptr && out_resize != nullptr);
    }

    if (sc) sc->Release();
    if (ctx) ctx->Release();
    if (dev) dev->Release();
    DestroyWindow(dummy_hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return ok;
}

} // namespace

Dx11Hook& Dx11Hook::instance() {
    static Dx11Hook inst;
    return inst;
}

Dx11Hook::~Dx11Hook() {
    uninstall();
}

bool Dx11Hook::install() {
    if (g_installed.load(std::memory_order_acquire)) return true;

    void* present_addr = nullptr;
    void* resize_addr = nullptr;
    if (!resolve_dxgi_vtable(present_addr, resize_addr)) {
        Logger::instance().warn("DX11", "Could not resolve IDXGISwapChain vtable");
        return false;
    }

    const MH_STATUS init_st = MH_Initialize();
    if (init_st != MH_OK && init_st != MH_ERROR_ALREADY_INITIALIZED) {
        Logger::instance().error("DX11", "MH_Initialize failed");
        return false;
    }

    if (MH_CreateHook(present_addr, reinterpret_cast<void*>(&hooked_present),
                      reinterpret_cast<void**>(&g_orig_present)) != MH_OK) {
        Logger::instance().error("DX11", "MH_CreateHook(Present) failed");
        return false;
    }

    if (MH_CreateHook(resize_addr, reinterpret_cast<void*>(&hooked_resize_buffers),
                      reinterpret_cast<void**>(&g_orig_resize_buffers)) != MH_OK) {
        MH_RemoveHook(present_addr);
        Logger::instance().error("DX11", "MH_CreateHook(ResizeBuffers) failed");
        return false;
    }

    g_target_present = present_addr;
    g_target_resize = resize_addr;

    if (MH_EnableHook(g_target_present) != MH_OK || MH_EnableHook(g_target_resize) != MH_OK) {
        MH_RemoveHook(g_target_present);
        MH_RemoveHook(g_target_resize);
        Logger::instance().error("DX11", "MH_EnableHook failed");
        return false;
    }

    g_installed.store(true, std::memory_order_release);
    Logger::instance().info("DX11", "DX11 Present & ResizeBuffers hooks installed");
    return true;
}

void Dx11Hook::uninstall() {
    if (!g_installed.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    if (g_target_present) {
        MH_DisableHook(g_target_present);
        MH_RemoveHook(g_target_present);
        g_target_present = nullptr;
    }
    if (g_target_resize) {
        MH_DisableHook(g_target_resize);
        MH_RemoveHook(g_target_resize);
        g_target_resize = nullptr;
    }

    std::lock_guard<std::mutex> lk(g_dx_mutex);
    if (g_hwnd && g_orig_wndproc) {
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_wndproc));
        g_orig_wndproc = nullptr;
    }
    if (g_imgui_ready.exchange(false, std::memory_order_acq_rel)) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    release_rtv();
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device)  { g_device->Release();  g_device = nullptr;  }
    g_hwnd = nullptr;
    g_present_wait_ema_ms.store(0.0f, std::memory_order_relaxed);
}

bool Dx11Hook::is_installed() const noexcept {
    return g_installed.load(std::memory_order_acquire);
}

uint64_t Dx11Hook::present_count() const noexcept {
    return g_present_count.load(std::memory_order_relaxed);
}

uint32_t Dx11Hook::present_thread_id() const noexcept {
    return g_present_tid.load(std::memory_order_relaxed);
}

float Dx11Hook::present_wait_ms() const noexcept {
    return g_present_wait_ema_ms.load(std::memory_order_relaxed);
}

Dx11FrameStats Dx11Hook::frame_stats() const noexcept {
    std::lock_guard<std::mutex> ft_lk(g_ft_mutex);
    Dx11FrameStats s{};
    s.last_ms = g_present_tracker.last_ms();
    s.avg_ms = g_present_tracker.avg_ms();
    s.p95_ms = g_present_tracker.p95_ms();
    s.fps = g_present_tracker.fps();
    s.present_wait_ms = g_present_wait_ema_ms.load(std::memory_order_relaxed);
    s.frames = g_present_tracker.frame_count();
    return s;
}

} // namespace a3perf

// Exported test/integration entry points for DX11 overlay harness verification
extern "C" {
__declspec(dllexport) bool __cdecl a3perf_dx11_install_hook(const wchar_t* ipc_name) {
    static a3perf::IpcChannel test_ipc;
    if (ipc_name && ipc_name[0] != L'\0') {
        test_ipc.open_or_create(ipc_name);
        a3perf::OverlayUI::instance().configure(&test_ipc, {});
    }
    return a3perf::Dx11Hook::instance().install();
}

__declspec(dllexport) void __cdecl a3perf_dx11_uninstall_hook() {
    a3perf::Dx11Hook::instance().uninstall();
}

__declspec(dllexport) void __cdecl a3perf_overlay_set_visible(bool v) {
    a3perf::OverlayUI::instance().set_visible(v);
}

__declspec(dllexport) uint64_t __cdecl a3perf_dx11_present_count() {
    return a3perf::Dx11Hook::instance().present_count();
}

__declspec(dllexport) void __cdecl a3perf_overlay_apply_preset(uint8_t preset_id) {
    a3perf::OverlayUI::instance().apply_preset_and_sync(static_cast<a3perf::PresetId>(preset_id));
}
}
