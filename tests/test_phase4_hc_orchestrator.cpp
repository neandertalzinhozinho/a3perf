#include "a3perf/cpu_topology.hpp"
#include "a3perf/hc_balancer.hpp"
#include "a3perf/process_manager.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main(int argc, char** argv) {
    using namespace a3perf;

    if (argc == 2 && std::strcmp(argv[1], "--sleep-child") == 0) {
        std::this_thread::sleep_for(std::chrono::seconds(30));
        return 0;
    }

    // 1. HcBalancer initial offload distribution test (20 groups -> 2 HCs)
    {
        std::vector<HcNodeState> hcs = {
            {3, 50.0f, true},
            {4, 50.0f, true}
        };
        std::vector<AiGroupInfo> groups;
        for (uint64_t i = 0; i < 20; ++i) {
            AiGroupInfo g{};
            g.group_id = i + 1;
            g.current_owner_id = 2; // Server
            g.unit_count = (i % 4 == 0) ? 8 : 4;
            g.nearest_player_dist_m = 300.0f + static_cast<float>(i) * 40.0f;
            g.in_combat = (i % 3 == 0);
            g.has_player = (i == 0);       // Must NOT transfer player group
            g.pinned_to_server = (i == 1); // Must NOT transfer pinned group
            groups.push_back(g);
        }

        HcBalanceParams params{};
        params.max_transfers_per_cycle = 32;
        params.now_sec = 100.0;

        const auto decisions = HcBalancer::compute_transfers(hcs, groups, params);
        std::printf("[INFO] Initial offload decisions: %zu (expected 18)\n", decisions.size());
        if (decisions.size() != 18) return fail("Expected 18 eligible AI groups offloaded");

        std::unordered_map<int32_t, float> load_by_hc;
        for (const auto& d : decisions) {
            if (d.group_id == 1 || d.group_id == 2) {
                return fail("Transferred protected player or server-pinned group");
            }
            const auto& g = groups[static_cast<size_t>(d.group_id - 1)];
            load_by_hc[d.target_owner_id] += HcBalancer::compute_group_weight(g);
        }
        std::printf("[INFO] HC3 weight=%.1f, HC4 weight=%.1f\n", load_by_hc[3], load_by_hc[4]);
        const float max_w = (load_by_hc[3] > load_by_hc[4]) ? load_by_hc[3] : load_by_hc[4];
        const float min_w = (load_by_hc[3] < load_by_hc[4]) ? load_by_hc[3] : load_by_hc[4];
        if ((max_w - min_w) / max_w > 0.15f) {
            return fail("Initial LPT load balance across 2 HCs was too uneven");
        }
    }

    // 2. HcBalancer FPS-stress continuous rebalancing test
    {
        std::vector<HcNodeState> hcs = {
            {3, 18.0f, true}, // Struggling HC1 (< 25 FPS)
            {4, 50.0f, true}  // Healthy HC2
        };
        std::vector<AiGroupInfo> groups;
        for (uint64_t i = 0; i < 10; ++i) {
            AiGroupInfo g{};
            g.group_id = i + 1;
            g.current_owner_id = (i < 6) ? 3 : 4;
            g.unit_count = 6;
            g.in_combat = (i == 0);
            g.last_transfer_time_sec = 0.0;
            groups.push_back(g);
        }

        HcBalanceParams params{};
        params.min_fps_threshold = 25.0f;
        params.max_load_imbalance = 0.20f;
        params.transfer_cooldown_sec = 15.0;
        params.now_sec = 50.0;
        params.max_transfers_per_cycle = 4;

        const auto rebal = HcBalancer::compute_transfers(hcs, groups, params);
        std::printf("[INFO] FPS-stress rebalance decisions from HC3 -> HC4: %zu\n", rebal.size());
        if (rebal.empty()) return fail("Expected rebalance transfers away from low-FPS HC3");
        for (const auto& d : rebal) {
            if (d.from_owner_id != 3 || d.target_owner_id != 4) {
                return fail("Expected transfers strictly from overloaded HC3 to HC4");
            }
        }
    }

    // 3. Affinity plan verification for Ryzen 5 4600G (12 threads)
    {
        const auto p_free = ProcessManager::compute_affinity_plan(12, false);
        const auto p_pin = ProcessManager::compute_affinity_plan(12, true);
        if (p_free.client_mask != 0ULL) return fail("Expected unrestricted client mask when pin_client_to_ccx0=false");
        if (p_pin.client_mask != 0x03FULL) return fail("Expected CCX0 mask 0x03F when pin_client_to_ccx0=true");
        if (p_pin.server_mask != 0x0C0ULL) return fail("Expected Server mask 0x0C0 (threads 6-7)");
        if (p_pin.hc_masks[0] != 0x300ULL) return fail("Expected HC1 mask 0x300 (threads 8-9)");
        if (p_pin.hc_masks[1] != 0xC00ULL) return fail("Expected HC2 mask 0xC00 (threads 10-11)");
    }

    // 4. Server config generation test
    {
        const auto cfg_path = std::filesystem::temp_directory_path() / "a3perf_test_server.cfg";
        A3PerfConfig cfg = A3PerfConfig::from_preset(PresetId::MultiCoreHC);
        if (!ProcessManager::write_local_server_cfg(cfg_path, cfg)) {
            return fail("Failed to generate local server cfg");
        }
        std::ifstream in(cfg_path);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::filesystem::remove(cfg_path);

        if (content.find("headlessClients[] = {\"127.0.0.1\"};") == std::string::npos ||
            content.find("BattlEye = 0;") == std::string::npos) {
            return fail("Generated server.cfg missing headlessClients or BattlEye=0");
        }
    }

    // 5. Real OS ProcessManager test: Job Object + Affinity Mask + Priority + Auto-Kill
    {
        wchar_t self_path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self_path, MAX_PATH);

        ProcessManager pm;
        uint32_t pid1 = 0, pid2 = 0;
        const auto plan = ProcessManager::compute_affinity_plan(12, true);

        if (!pm.spawn_managed_process("TestHC1", self_path, L"--sleep-child", L"",
                                      plan.hc_masks[0], ABOVE_NORMAL_PRIORITY_CLASS, true, &pid1)) {
            return fail("Failed to spawn managed TestHC1 process");
        }
        if (!pm.spawn_managed_process("TestHC2", self_path, L"--sleep-child", L"",
                                      plan.hc_masks[1], ABOVE_NORMAL_PRIORITY_CLASS, true, &pid2)) {
            return fail("Failed to spawn managed TestHC2 process");
        }

        HANDLE h1 = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid1);
        HANDLE h2 = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid2);
        if (!h1 || !h2) return fail("Failed to open spawned child handles");

        DWORD_PTR m1 = 0, m2 = 0, sys_m = 0;
        GetProcessAffinityMask(h1, &m1, &sys_m);
        GetProcessAffinityMask(h2, &m2, &sys_m);
        const DWORD pr1 = GetPriorityClass(h1);
        const DWORD pr2 = GetPriorityClass(h2);

        std::printf("[INFO] OS verified TestHC1(PID=%u mask=0x%llX prio=0x%lX) TestHC2(PID=%u mask=0x%llX prio=0x%lX)\n",
                    pid1, static_cast<unsigned long long>(m1), static_cast<unsigned long>(pr1),
                    pid2, static_cast<unsigned long long>(m2), static_cast<unsigned long>(pr2));

        if (m1 != (plan.hc_masks[0] & sys_m) || m2 != (plan.hc_masks[1] & sys_m)) {
            CloseHandle(h1); CloseHandle(h2);
            return fail("Real OS process affinity masks did not match CCX1 plan");
        }
        if (pr1 != ABOVE_NORMAL_PRIORITY_CLASS || pr2 != ABOVE_NORMAL_PRIORITY_CLASS) {
            CloseHandle(h1); CloseHandle(h2);
            return fail("Real OS process priority did not match ABOVE_NORMAL_PRIORITY_CLASS");
        }

        // Stop all via Job Object and verify both children die immediately
        pm.stop_all();
        const DWORD w1 = WaitForSingleObject(h1, 2000);
        const DWORD w2 = WaitForSingleObject(h2, 2000);
        CloseHandle(h1);
        CloseHandle(h2);

        if (w1 != WAIT_OBJECT_0 || w2 != WAIT_OBJECT_0) {
            return fail("Job Object termination did not clean up managed child processes");
        }
    }

    // 6. Universal CPU Topology adaptation tests (any CPU: 4600G, 5800X3D, 7950X3D, Intel Hybrid, 6C/6T, 4C/4T + real host)
    {
        // 6a. Ryzen 7 5800X3D / 7800X3D (8C/16T, single L3 96MB domain)
        CpuTopology t5800{};
        t5800.logical_cpus = 16;
        t5800.physical_cores = 8;
        t5800.has_smt = true;
        t5800.kind = CpuTopologyKind::SingleDomain;
        t5800.system_mask = 0xFFFFULL;
        t5800.l3_domains.push_back({0xFFFFULL, 98304});
        for (uint32_t i = 0; i < 16; i += 2) t5800.core_masks.push_back(3ULL << i);
        const auto p5800 = compute_universal_affinity_plan(t5800);
        if (!p5800.isolation_supported) return fail("5800X3D should support isolation");
        if (p5800.client_primary_mask != 0x0FFFULL || p5800.secondary_mask != 0xF000ULL) {
            return fail("5800X3D should allocate 12T Host (0x0FFF) + 4T Workers (0xF000)");
        }
        if ((p5800.client_primary_mask & p5800.secondary_mask) != 0ULL) return fail("5800X3D masks overlap");
        if ((p5800.client_primary_mask | p5800.secondary_mask) != 0xFFFFULL) return fail("5800X3D wasted threads");

        // 6b. Ryzen 9 7950X3D (16C/32T, asymmetric 2-CCD: CCD0 96MB V-Cache + CCD1 32MB)
        CpuTopology t7950{};
        t7950.logical_cpus = 32;
        t7950.physical_cores = 16;
        t7950.has_smt = true;
        t7950.kind = CpuTopologyKind::MultiCcxOrCcd;
        t7950.system_mask = 0xFFFFFFFFULL;
        t7950.l3_domains.push_back({0x0000FFFFULL, 98304});
        t7950.l3_domains.push_back({0xFFFF0000ULL, 32768});
        const auto p7950 = compute_universal_affinity_plan(t7950);
        if (p7950.client_primary_mask != 0x0000FFFFULL || p7950.secondary_mask != 0xFFFF0000ULL) {
            return fail("7950X3D should pin Host to 96MB V-Cache CCD0 and Workers to CCD1");
        }

        // 6c. Intel Hybrid i5-13600K (6P/12T + 8E/8T = 20T)
        CpuTopology t13600{};
        t13600.logical_cpus = 20;
        t13600.physical_cores = 14;
        t13600.has_smt = true;
        t13600.kind = CpuTopologyKind::HybridPE;
        t13600.system_mask = 0xFFFFFULL;
        t13600.p_core_mask = 0x00FFFULL;
        t13600.e_core_mask = 0xFF000ULL;
        const auto p13600 = compute_universal_affinity_plan(t13600);
        if (p13600.client_primary_mask != 0x00FFFULL || p13600.secondary_mask != 0xFF000ULL) {
            return fail("Intel Hybrid should pin Host to P-Cores and Workers to E-Cores");
        }

        // 6d. Small CPU (4C/4T) — must disable rigid isolation to avoid OS starvation
        const auto p4c = compute_universal_affinity_plan(make_synthetic_topology(4));
        if (p4c.isolation_supported || p4c.client_primary_mask != 0ULL || p4c.secondary_mask != 0ULL) {
            return fail("4T CPU must not force rigid process isolation");
        }

        // 6e. Real Host CPU topology check
        const auto host_topo = detect_host_cpu_topology();
        const auto host_plan = compute_universal_affinity_plan(host_topo);
        std::printf("[INFO] Host CPU detected: %s (phys=%u, log=%u, L3_domains=%zu, pri=0x%llX, sec=0x%llX, cpuCount=%u/%u)\n",
                    host_plan.summary.c_str(),
                    host_topo.physical_cores,
                    host_topo.logical_cpus,
                    host_topo.l3_domains.size(),
                    static_cast<unsigned long long>(host_plan.client_primary_mask),
                    static_cast<unsigned long long>(host_plan.secondary_mask),
                    host_plan.client_cpu_count_isolated,
                    host_plan.client_cpu_count_free);
        if (host_topo.logical_cpus == 0 || host_topo.system_mask == 0) {
            return fail("detect_host_cpu_topology returned empty CPU info");
        }
        if (host_plan.isolation_supported) {
            if ((host_plan.client_primary_mask & host_plan.secondary_mask) != 0ULL) {
                return fail("Host topology plan has overlapping primary/secondary masks");
            }
            if ((host_plan.client_primary_mask & ~host_topo.system_mask) != 0ULL ||
                (host_plan.secondary_mask & ~host_topo.system_mask) != 0ULL) {
                return fail("Host topology plan contains bits outside system_mask");
            }
            if ((host_plan.client_primary_mask | host_plan.secondary_mask) != host_topo.system_mask) {
                return fail("Host topology plan did not cover 100% of system_mask logical CPUs");
            }
        }
    }

    std::printf("[PASS] Phase 4 HC Balancer, Affinity CCX, Server Config, and Job Object tests passed!\n");
    return 0;
}
