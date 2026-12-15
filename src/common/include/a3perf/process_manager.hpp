#pragma once

#include "a3perf/config.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace a3perf {

struct AffinityPlan {
    uint64_t client_mask = 0; // 0 = unrestricted
    uint32_t client_priority = 0x00000080; // HIGH_PRIORITY_CLASS
    uint64_t server_mask = 0;
    uint32_t server_priority = 0x00008000; // ABOVE_NORMAL_PRIORITY_CLASS
    uint64_t hc_masks[kMaxHeadlessClients]{};
    uint32_t hc_priority = 0x00008000; // ABOVE_NORMAL_PRIORITY_CLASS
};

struct ManagedChild {
    std::string label;
    uint32_t pid = 0;
    void* process_handle = nullptr;
    uint64_t affinity_mask = 0;
    uint32_t priority_class = 0;
};

class ProcessManager {
public:
    ProcessManager() = default;
    ~ProcessManager();

    ProcessManager(const ProcessManager&) = delete;
    ProcessManager& operator=(const ProcessManager&) = delete;

    // Computes optimal CCX-aware affinity masks for any logical CPU count (specifically tuned for 12T Ryzen 5 4600G).
    static AffinityPlan compute_affinity_plan(uint32_t logical_cpus, bool pin_client_to_ccx0);

    // Strips quotes, directory prefixes, and trailing ".pbo" (case-insensitive) for clean server.cfg template names.
    static std::string sanitize_mission_template(const std::string& raw);

    // Generates a clean local-only Arma 3 server.cfg without touching the game install directory.
    static bool write_local_server_cfg(const std::filesystem::path& out_path, const A3PerfConfig& cfg);

    // Spawns an arbitrary process assigned to our Windows Job Object with exact affinity & priority.
    bool spawn_managed_process(
        const std::string& label,
        const std::wstring& exe_path,
        const std::wstring& args,
        const std::wstring& working_dir,
        uint64_t affinity_mask,
        uint32_t priority_class,
        bool hide_window,
        uint32_t* out_pid = nullptr);

    // 1-Click Multi-Core Local Session: server + 1..2 HCs + client connected to 127.0.0.1.
    bool launch_multicore_session(
        const A3PerfConfig& cfg,
        const std::filesystem::path& mod_dir,
        const std::filesystem::path& runtime_dir);

    // v0.6.1: Spawns ONLY 1..2 Headless Clients on CCX1 (T8-T9, T10-T11) cloning the user's mods
    // to connect directly into the user's own Host LAN game on 127.0.0.1:<port>.
    bool launch_hcs_for_host_lan(
        const A3PerfConfig& cfg,
        const std::filesystem::path& mod_dir,
        const std::filesystem::path& runtime_dir);

    // v0.9.27 Fase 2: Spawns a hidden Dedicated Server on CCX1 (0xFC0, T6-T11) with ephemeral
    // a3perf_server.cfg configured for mission_template, loopback=1, kickDuplicate=0.
    bool launch_dedicated_only_ccx1(
        const A3PerfConfig& cfg,
        const std::filesystem::path& mod_dir,
        const std::filesystem::path& runtime_dir,
        const std::string& mission_template);

    // 1-Click Normal SP / Editor Launch with @a3perf (no BattlEye).
    bool launch_single_client(
        const A3PerfConfig& cfg,
        const std::filesystem::path& mod_dir);

    // Terminates all managed processes cleanly by closing the Job Object.
    void stop_all();

    // Trims working sets of alive managed HC/Server child processes ("HC*", "DedicatedCCX1", "LocalServer").
    // When force=false, trims only under memory pressure (AvailPhys < 3.5 GB or process WS > 2.4 GB).
    size_t trim_hc_working_sets(bool force = false);

    bool is_any_running() const;
    std::string status_summary() const;
    std::vector<ManagedChild> snapshot_children() const;

private:
    bool ensure_job_object_locked();
    static std::wstring build_mod_param(const A3PerfConfig& cfg, const std::filesystem::path& mod_dir);

    mutable std::mutex mutex_;
    void* job_handle_ = nullptr;
    std::vector<ManagedChild> children_;
};

} // namespace a3perf
