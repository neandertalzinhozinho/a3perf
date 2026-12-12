#include "a3perf/config.hpp"
#include "a3perf/ipc.hpp"
#include "a3perf/job_system.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

static int run_ipc_child(const std::wstring& map_name) {
    using namespace a3perf;
    IpcChannel ipc;
    if (!ipc.open_or_create(map_name)) return 10;

    ipc.touch_client_heartbeat(GetCurrentProcessId());

    // Wait for parent's MaxFps config (target_fps == 77.0f sentinel)
    SharedConfigPod cfg{};
    uint32_t seq = 0;
    bool got = false;
    for (int i = 0; i < 200; ++i) {
        if (ipc.read_config(cfg, seq) && std::fabs(cfg.target_fps - 77.0f) < 0.01f) {
            got = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!got) return 11;

    // Publish telemetry + HC slot + bidirectional config update back to parent
    FrameTelemetry ft{};
    ft.fps = 88.5f;
    ft.frame_time_ms = 11.3f;
    ft.units_tracked = 240;
    ft.units_culled = 95;
    ft.role = ProcessRole::ClientMP;

    CpuSnapshot cpu{};
    cpu.logical_count = 12;
    cpu.total_usage_pct = 42.5f;
    ipc.publish_telemetry(ft, cpu);

    SharedHcSlot hc{};
    hc.pid = GetCurrentProcessId();
    hc.owner_id = 3;
    hc.fps = 49.0f;
    hc.local_groups = 18;
    hc.local_units = 112;
    hc.active = 1;
    hc.heartbeat_ms = IpcChannel::now_epoch_ms();
    ipc.publish_hc_slot(0, hc);

    cfg.target_fps = 91.0f;
    ipc.publish_config(cfg);

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return 0;
}

int main(int argc, char** argv) {
    using namespace a3perf;

    if (argc == 3 && std::strcmp(argv[1], "--ipc-child") == 0) {
        std::wstring wname(argv[2], argv[2] + std::strlen(argv[2]));
        return run_ipc_child(wname);
    }

    // 1. WorkerPool real parallelism & parallel_for test
    {
        WorkerPool pool;
        pool.start(4);
        if (pool.thread_count() != 4) return fail("WorkerPool thread count mismatch");

        std::mutex tid_mtx;
        std::set<DWORD> tids;
        std::vector<std::future<void>> futs;
        for (int i = 0; i < 16; ++i) {
            futs.push_back(pool.submit([&]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                std::lock_guard<std::mutex> lk(tid_mtx);
                tids.insert(GetCurrentThreadId());
            }));
        }
        for (auto& f : futs) f.get();
        std::printf("[INFO] WorkerPool distinct worker threads observed: %zu\n", tids.size());
        if (tids.size() < 2) return fail("Expected parallel execution across multiple worker threads");

        constexpr size_t N = 10000;
        std::vector<uint64_t> out(N, 0);
        pool.parallel_for(N, 128, [&](size_t b, size_t e) {
            for (size_t i = b; i < e; ++i) {
                out[i] = i * 3ULL + 7ULL;
            }
        });
        for (size_t i = 0; i < N; ++i) {
            if (out[i] != i * 3ULL + 7ULL) return fail("parallel_for produced wrong result");
        }

        // P0 regression: parallel_for chamado DE worker (caminho real culling/dynsim)
        // + stress com flush da fila (cópias tardias não podem tocar stack morta).
        {
            constexpr size_t M = 4096;
            std::vector<uint64_t> out2(M, 0);
            std::atomic<int> worker_pf_errors{0};
            for (int iter = 0; iter < 30; ++iter) {
                auto fut = pool.submit([&]() {
                    try {
                        pool.parallel_for(M, 64, [&](size_t b, size_t e) {
                            for (size_t i = b; i < e; ++i) out2[i] = i + 1000ULL;
                            std::this_thread::sleep_for(std::chrono::microseconds(50));
                        });
                    } catch (...) {
                        worker_pf_errors.fetch_add(1, std::memory_order_relaxed);
                    }
                });
                fut.get();
                // Flush: tarefas extras forçam qualquer cópia tardia a executar já.
                std::vector<std::future<void>> flush;
                for (int k = 0; k < 8; ++k) flush.push_back(pool.submit([]() {}));
                for (auto& f2 : flush) f2.get();
                for (size_t i = 0; i < M; ++i) {
                    if (out2[i] != i + 1000ULL) return fail("parallel_for from worker produced wrong result");
                }
            }
            if (worker_pf_errors.load() != 0) return fail("parallel_for from worker threw");
                std::printf("[INFO] parallel_for from worker + stress OK (30 iters)\n");
        }
        pool.stop();
    }

    // 2. DoubleBuffer snapshot test
    {
        struct Snap { uint64_t tick = 0; std::vector<int> values; };
        DoubleBuffer<Snap> db;
        std::atomic<bool> done{false};
        std::atomic<bool> corrupted{false};

        std::thread reader([&]() {
            Snap local;
            while (!done.load(std::memory_order_acquire)) {
                db.read_copy(local);
                if (!local.values.empty()) {
                    for (int v : local.values) {
                        if (v != static_cast<int>(local.tick)) {
                            corrupted.store(true, std::memory_order_relaxed);
                        }
                    }
                }
            }
        });

        for (uint64_t t = 1; t <= 200; ++t) {
            auto& w = db.write_buffer();
            w.tick = t;
            w.values.assign(64, static_cast<int>(t));
            db.publish();
        }
        done.store(true, std::memory_order_release);
        reader.join();
        if (corrupted.load()) return fail("DoubleBuffer read saw torn snapshot");
    }

    // 3. BudgetedCommandQueue strict time budget test
    {
        BudgetedCommandQueue q;
        int executed_total = 0;
        for (int i = 0; i < 40; ++i) {
            q.push([&]() {
                // Spin ~0.15ms per command
                const auto t0 = std::chrono::steady_clock::now();
                while (std::chrono::duration<float, std::milli>(
                           std::chrono::steady_clock::now() - t0).count() < 0.15f) {
                }
                ++executed_total;
            });
        }

        const auto first_drain = q.drain(0.5f);
        std::printf("[INFO] Budget drain #1: executed=%u remaining=%u elapsed=%.3fms\n",
                    first_drain.executed, first_drain.remaining, first_drain.elapsed_ms);
        if (first_drain.executed == 0 || first_drain.remaining == 0) {
            return fail("Expected budgeted drain to execute some commands and defer the rest");
        }
        if (first_drain.elapsed_ms > 5.0f) {
            return fail("Budgeted drain wildly exceeded budget");
        }

        int frames = 1;
        while (q.pending_count() > 0 && frames < 100) {
            q.drain(0.5f);
            ++frames;
        }
        if (executed_total != 40) return fail("Not all queued commands eventually executed");
    }

    // 4. Config presets & JSON persistence test
    {
        const auto tmp_cfg = std::filesystem::temp_directory_path() / "a3perf_test_config.json";
        const PresetId presets[] = {
            PresetId::MaxFps, PresetId::Balanced, PresetId::Fidelity, PresetId::MultiCoreHC
        };
        for (PresetId p : presets) {
            A3PerfConfig a = A3PerfConfig::from_preset(p);
            a.extra_mods = "@CBA_A3";
            if (!a.save_to_file(tmp_cfg)) return fail("Failed to save config JSON");
            A3PerfConfig b;
            if (!b.load_from_file(tmp_cfg)) return fail("Failed to load config JSON");
            if (b.pod.preset != a.pod.preset ||
                std::fabs(b.pod.apply_budget_ms - a.pod.apply_budget_ms) > 0.001f ||
                std::fabs(b.pod.culling_max_dist_m - a.pod.culling_max_dist_m) > 0.01f ||
                b.pod.hc_count != a.pod.hc_count ||
                b.extra_mods != "@CBA_A3") {
                return fail("Config JSON round-trip mismatch");
            }
        }
        std::filesystem::remove(tmp_cfg);
    }

    // 5. Two-process bidirectional IPC test
    {
        const std::wstring map_name = L"Local\\A3Perf_TestIPC_" + std::to_wstring(GetCurrentProcessId());
        IpcChannel parent_ipc;
        if (!parent_ipc.open_or_create(map_name)) return fail("Parent failed to create IPC mapping");
        parent_ipc.touch_launcher_heartbeat(GetCurrentProcessId());

        auto cfg = A3PerfConfig::from_preset(PresetId::MaxFps).pod;
        cfg.target_fps = 77.0f;
        parent_ipc.publish_config(cfg);

        wchar_t self_path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self_path, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(self_path) + L"\" --ipc-child " + map_name;

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmd_mut(cmd.begin(), cmd.end());
        cmd_mut.push_back(L'\0');

        if (!CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            return fail("Failed to spawn IPC child process");
        }

        const DWORD wait_res = WaitForSingleObject(pi.hProcess, 10000);
        DWORD exit_code = 999;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);

        if (wait_res != WAIT_OBJECT_0 || exit_code != 0) {
            std::fprintf(stderr, "[FAIL] IPC child process failed (wait=%lu, exit=%lu)\n",
                         static_cast<unsigned long>(wait_res), static_cast<unsigned long>(exit_code));
            return 1;
        }

        FrameTelemetry ft{};
        CpuSnapshot cpu{};
        uint32_t tseq = 0;
        if (!parent_ipc.read_telemetry(ft, cpu, tseq)) return fail("Parent did not receive child telemetry");
        if (std::fabs(ft.fps - 88.5f) > 0.01f || ft.units_culled != 95) {
            return fail("Child telemetry values mismatch");
        }

        SharedServerSlot srv{};
        SharedHcSlot hcs[kMaxHeadlessClients]{};
        parent_ipc.read_cluster(srv, hcs);
        if (!hcs[0].active || hcs[0].local_units != 112 || hcs[0].owner_id != 3) {
            return fail("Child HC slot values mismatch");
        }

        const auto updated_cfg = parent_ipc.read_config_latest();
        if (std::fabs(updated_cfg.target_fps - 91.0f) > 0.01f) {
            return fail("Parent did not receive bidirectional config update from child");
        }

        std::printf("[INFO] Two-process IPC verified: child fps=%.1f, HC0 units=%u, updated target_fps=%.1f\n",
                    ft.fps, hcs[0].local_units, updated_cfg.target_fps);
    }

    std::printf("[PASS] Phase 2 Job System, Config JSON, and Cross-Process IPC tests passed!\n");
    return 0;
}
