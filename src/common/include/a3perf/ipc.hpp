#pragma once

#include "a3perf/config.hpp"
#include "a3perf/types.hpp"

#include <atomic>
#include <cstdint>
#include <string>

namespace a3perf {

constexpr uint32_t kIpcMagic = 0x41335046u; // 'A3PF'
constexpr uint32_t kIpcVersion = 10u;
constexpr const wchar_t* kDefaultIpcName = L"Local\\A3Perf_SharedState_v10";
constexpr size_t kMaxCapturedModsLen = 8192;
constexpr size_t kMaxCapturedDirLen = 512;

struct SharedHcSlot {
    uint32_t pid = 0;
    int32_t owner_id = -1; // Arma 3 network client owner ID
    float fps = 0.0f;
    float frame_time_ms = 0.0f;
    uint32_t local_groups = 0;
    uint32_t local_units = 0;
    uint64_t heartbeat_ms = 0;
    uint8_t active = 0;
    uint8_t pad[7]{};
};

struct SharedServerSlot {
    uint32_t pid = 0;
    float fps = 0.0f;
    float frame_time_ms = 0.0f;
    uint32_t total_ai_groups = 0;
    uint32_t transferred_groups = 0;
    uint32_t rebalances_count = 0;
    uint64_t heartbeat_ms = 0;
    uint8_t active = 0;
    uint8_t pad[7]{};
};

struct SharedIpcBlock {
    uint32_t magic = 0;
    uint32_t version = 0;

    // Seqlock-protected configuration (writable by both Launcher and DLL Overlay)
    std::atomic<uint32_t> config_seq{0};
    SharedConfigPod config{};

    // Seqlock-protected client telemetry (written by DLL, read by Launcher)
    std::atomic<uint32_t> telemetry_seq{0};
    FrameTelemetry client_telemetry{};
    CpuSnapshot cpu_snapshot{};

    // Heartbeats & PIDs
    std::atomic<uint32_t> client_pid{0};
    std::atomic<uint64_t> client_heartbeat_ms{0};
    std::atomic<uint32_t> launcher_pid{0};
    std::atomic<uint64_t> launcher_heartbeat_ms{0};

    // Server & HC slots (seqlock protected)
    std::atomic<uint32_t> cluster_seq{0};
    SharedServerSlot server{};
    SharedHcSlot hcs[kMaxHeadlessClients]{};

    // v0.6.0: Captured live Arma 3 client environment (-mod=... & install dir) for 1-Click Auto-Clone HC
    std::atomic<uint32_t> env_seq{0};
    uint32_t captured_mod_count = 0;
    char captured_arma_dir[kMaxCapturedDirLen]{};
    char captured_mods[kMaxCapturedModsLen]{};
};

class IpcChannel {
public:
    IpcChannel() = default;
    ~IpcChannel();

    IpcChannel(const IpcChannel&) = delete;
    IpcChannel& operator=(const IpcChannel&) = delete;

    // Opens or creates the named shared-memory mapping.
    bool open_or_create(const std::wstring& mapping_name = kDefaultIpcName);
    void close();

    bool is_open() const noexcept { return block_ != nullptr; }

    // Config sync (lock-free seqlock)
    void publish_config(const SharedConfigPod& cfg);
    bool read_config(SharedConfigPod& out, uint32_t& last_seen_seq) const;
    SharedConfigPod read_config_latest() const;

    // Telemetry sync
    void publish_telemetry(const FrameTelemetry& ft, const CpuSnapshot& cpu);
    bool read_telemetry(FrameTelemetry& ft, CpuSnapshot& cpu, uint32_t& last_seen_seq) const;

    // Heartbeats
    void touch_client_heartbeat(uint32_t pid);
    void touch_launcher_heartbeat(uint32_t pid);
    bool is_client_alive(uint64_t timeout_ms = 3000) const;
    bool is_launcher_alive(uint64_t timeout_ms = 3000) const;

    // Server & HC cluster state
    void publish_server_slot(const SharedServerSlot& srv);
    void publish_hc_slot(uint32_t slot_index, const SharedHcSlot& hc);
    void read_cluster(SharedServerSlot& srv, SharedHcSlot (&hcs)[kMaxHeadlessClients]) const;

    // v0.6.0: Client command-line mod list capture for Auto-Clone Server/HC
    void publish_client_env(const std::string& arma_dir, const std::string& mods, uint32_t mod_count);
    bool read_client_env(std::string& arma_dir, std::string& mods, uint32_t& mod_count, uint32_t& last_seen_seq) const;

    static uint64_t now_epoch_ms();

private:
    void* mapping_handle_ = nullptr;
    SharedIpcBlock* block_ = nullptr;
};

} // namespace a3perf
