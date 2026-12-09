#include "a3perf/ipc.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <chrono>
#include <cstring>
#include <thread>

namespace a3perf {

IpcChannel::~IpcChannel() {
    close();
}

uint64_t IpcChannel::now_epoch_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool IpcChannel::open_or_create(const std::wstring& mapping_name) {
    close();

    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(sizeof(SharedIpcBlock)),
        mapping_name.c_str());

    if (!hMap) {
        return false;
    }

    const bool already_exists = (GetLastError() == ERROR_ALREADY_EXISTS);
    void* view = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedIpcBlock));
    if (!view) {
        CloseHandle(hMap);
        return false;
    }

    mapping_handle_ = hMap;
    block_ = reinterpret_cast<SharedIpcBlock*>(view);

    if (!already_exists || block_->magic != kIpcMagic || block_->version != kIpcVersion) {
        std::memset(block_, 0, sizeof(SharedIpcBlock));
        block_->magic = kIpcMagic;
        block_->version = kIpcVersion;
        block_->config = A3PerfConfig::from_preset(PresetId::Balanced).pod;
        block_->config_seq.store(2, std::memory_order_release);
        block_->telemetry_seq.store(0, std::memory_order_release);
        block_->cluster_seq.store(0, std::memory_order_release);
        block_->env_seq.store(0, std::memory_order_release);
    }

    return true;
}

void IpcChannel::close() {
    if (block_) {
        UnmapViewOfFile(block_);
        block_ = nullptr;
    }
    if (mapping_handle_) {
        CloseHandle(static_cast<HANDLE>(mapping_handle_));
        mapping_handle_ = nullptr;
    }
}

void IpcChannel::publish_config(const SharedConfigPod& cfg) {
    if (!block_) return;
    // Acquire odd sequence slot (supports multiple writers via CAS loop)
    uint32_t seq = block_->config_seq.load(std::memory_order_relaxed);
    for (;;) {
        if (seq & 1u) {
            std::this_thread::yield();
            seq = block_->config_seq.load(std::memory_order_relaxed);
            continue;
        }
        if (block_->config_seq.compare_exchange_weak(
                seq, seq + 1u, std::memory_order_acquire, std::memory_order_relaxed)) {
            break;
        }
    }
    block_->config = cfg;
    block_->config_seq.store(seq + 2u, std::memory_order_release);
}

bool IpcChannel::read_config(SharedConfigPod& out, uint32_t& last_seen_seq) const {
    if (!block_) return false;
    for (int tries = 0; tries < 16; ++tries) {
        const uint32_t s1 = block_->config_seq.load(std::memory_order_acquire);
        if (s1 == 0 || (s1 & 1u)) {
            std::this_thread::yield();
            continue;
        }
        if (s1 == last_seen_seq) {
            return false;
        }
        const SharedConfigPod copy = block_->config;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = block_->config_seq.load(std::memory_order_relaxed);
        if (s1 == s2) {
            out = copy;
            last_seen_seq = s1;
            return true;
        }
    }
    return false;
}

SharedConfigPod IpcChannel::read_config_latest() const {
    SharedConfigPod out{};
    uint32_t seq = 0;
    if (!read_config(out, seq)) {
        out = A3PerfConfig::from_preset(PresetId::Balanced).pod;
    }
    return out;
}

void IpcChannel::publish_telemetry(const FrameTelemetry& ft, const CpuSnapshot& cpu) {
    if (!block_) return;
    uint32_t seq = block_->telemetry_seq.load(std::memory_order_relaxed);
    if (seq & 1u) ++seq;
    block_->telemetry_seq.store(seq + 1u, std::memory_order_release);
    block_->client_telemetry = ft;
    block_->cpu_snapshot = cpu;
    block_->telemetry_seq.store(seq + 2u, std::memory_order_release);
}

bool IpcChannel::read_telemetry(FrameTelemetry& ft, CpuSnapshot& cpu, uint32_t& last_seen_seq) const {
    if (!block_) return false;
    for (int tries = 0; tries < 16; ++tries) {
        const uint32_t s1 = block_->telemetry_seq.load(std::memory_order_acquire);
        if (s1 == 0 || (s1 & 1u)) {
            std::this_thread::yield();
            continue;
        }
        if (s1 == last_seen_seq) {
            return false;
        }
        const FrameTelemetry ft_copy = block_->client_telemetry;
        const CpuSnapshot cpu_copy = block_->cpu_snapshot;
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = block_->telemetry_seq.load(std::memory_order_relaxed);
        if (s1 == s2) {
            ft = ft_copy;
            cpu = cpu_copy;
            last_seen_seq = s1;
            return true;
        }
    }
    return false;
}

void IpcChannel::touch_client_heartbeat(uint32_t pid) {
    if (!block_) return;
    block_->client_pid.store(pid, std::memory_order_relaxed);
    block_->client_heartbeat_ms.store(now_epoch_ms(), std::memory_order_release);
}

void IpcChannel::touch_launcher_heartbeat(uint32_t pid) {
    if (!block_) return;
    block_->launcher_pid.store(pid, std::memory_order_relaxed);
    block_->launcher_heartbeat_ms.store(now_epoch_ms(), std::memory_order_release);
}

bool IpcChannel::is_client_alive(uint64_t timeout_ms) const {
    if (!block_) return false;
    const uint64_t hb = block_->client_heartbeat_ms.load(std::memory_order_acquire);
    if (hb == 0) return false;
    const uint64_t now = now_epoch_ms();
    return (now >= hb) && ((now - hb) <= timeout_ms);
}

bool IpcChannel::is_launcher_alive(uint64_t timeout_ms) const {
    if (!block_) return false;
    const uint64_t hb = block_->launcher_heartbeat_ms.load(std::memory_order_acquire);
    if (hb == 0) return false;
    const uint64_t now = now_epoch_ms();
    return (now >= hb) && ((now - hb) <= timeout_ms);
}

void IpcChannel::publish_server_slot(const SharedServerSlot& srv) {
    if (!block_) return;
    uint32_t seq = block_->cluster_seq.load(std::memory_order_relaxed);
    for (;;) {
        if (seq & 1u) {
            std::this_thread::yield();
            seq = block_->cluster_seq.load(std::memory_order_relaxed);
            continue;
        }
        if (block_->cluster_seq.compare_exchange_weak(
                seq, seq + 1u, std::memory_order_acquire, std::memory_order_relaxed)) {
            break;
        }
    }
    block_->server = srv;
    block_->cluster_seq.store(seq + 2u, std::memory_order_release);
}

void IpcChannel::publish_hc_slot(uint32_t slot_index, const SharedHcSlot& hc) {
    if (!block_ || slot_index >= kMaxHeadlessClients) return;
    uint32_t seq = block_->cluster_seq.load(std::memory_order_relaxed);
    for (;;) {
        if (seq & 1u) {
            std::this_thread::yield();
            seq = block_->cluster_seq.load(std::memory_order_relaxed);
            continue;
        }
        if (block_->cluster_seq.compare_exchange_weak(
                seq, seq + 1u, std::memory_order_acquire, std::memory_order_relaxed)) {
            break;
        }
    }
    block_->hcs[slot_index] = hc;
    block_->cluster_seq.store(seq + 2u, std::memory_order_release);
}

void IpcChannel::read_cluster(SharedServerSlot& srv, SharedHcSlot (&hcs)[kMaxHeadlessClients]) const {
    if (!block_) return;
    for (int tries = 0; tries < 16; ++tries) {
        const uint32_t s1 = block_->cluster_seq.load(std::memory_order_acquire);
        if (s1 & 1u) {
            std::this_thread::yield();
            continue;
        }
        const SharedServerSlot srv_copy = block_->server;
        SharedHcSlot hcs_copy[kMaxHeadlessClients]{};
        for (uint32_t i = 0; i < kMaxHeadlessClients; ++i) {
            hcs_copy[i] = block_->hcs[i];
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = block_->cluster_seq.load(std::memory_order_relaxed);
        if (s1 == s2) {
            srv = srv_copy;
            for (uint32_t i = 0; i < kMaxHeadlessClients; ++i) {
                hcs[i] = hcs_copy[i];
            }
            return;
        }
    }
}

void IpcChannel::publish_client_env(const std::string& arma_dir, const std::string& mods, uint32_t mod_count) {
    if (!block_) return;
    uint32_t seq = block_->env_seq.load(std::memory_order_relaxed);
    if (seq & 1u) ++seq;
    block_->env_seq.store(seq + 1u, std::memory_order_release);
    block_->captured_mod_count = mod_count;
    std::memset(block_->captured_arma_dir, 0, sizeof(block_->captured_arma_dir));
    std::memset(block_->captured_mods, 0, sizeof(block_->captured_mods));
    if (!arma_dir.empty()) {
        std::strncpy(block_->captured_arma_dir, arma_dir.c_str(), sizeof(block_->captured_arma_dir) - 1);
    }
    if (!mods.empty()) {
        std::strncpy(block_->captured_mods, mods.c_str(), sizeof(block_->captured_mods) - 1);
    }
    block_->env_seq.store(seq + 2u, std::memory_order_release);
}

bool IpcChannel::read_client_env(std::string& arma_dir, std::string& mods, uint32_t& mod_count, uint32_t& last_seen_seq) const {
    if (!block_) return false;
    for (int tries = 0; tries < 16; ++tries) {
        const uint32_t s1 = block_->env_seq.load(std::memory_order_acquire);
        if (s1 == 0 || (s1 & 1u)) {
            std::this_thread::yield();
            continue;
        }
        if (s1 == last_seen_seq) {
            return false;
        }
        const uint32_t cnt = block_->captured_mod_count;
        char dir_buf[kMaxCapturedDirLen]{};
        char mods_buf[kMaxCapturedModsLen]{};
        std::memcpy(dir_buf, block_->captured_arma_dir, sizeof(dir_buf));
        std::memcpy(mods_buf, block_->captured_mods, sizeof(mods_buf));
        dir_buf[sizeof(dir_buf) - 1] = '\0';
        mods_buf[sizeof(mods_buf) - 1] = '\0';
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = block_->env_seq.load(std::memory_order_relaxed);
        if (s1 == s2) {
            arma_dir = dir_buf;
            mods = mods_buf;
            mod_count = cnt;
            last_seen_seq = s1;
            return true;
        }
    }
    return false;
}

} // namespace a3perf
