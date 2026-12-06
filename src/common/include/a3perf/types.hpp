#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace a3perf {

constexpr uint32_t kMaxLogicalCpus = 64;
constexpr uint32_t kMaxHeadlessClients = 4;

enum class ProcessRole : uint8_t {
    Unknown = 0,
    ClientSP = 1,       // Singleplayer / Editor solo
    ClientMP = 2,       // Multiplayer client (connected to local or remote server)
    HostLAN = 3,        // Listen server (player + server in one process)
    DedicatedServer = 4,// arma3server_x64.exe
    HeadlessClient = 5  // arma3server_x64.exe / arma3_x64.exe -client (no interface)
};

enum class PresetId : uint8_t {
    MaxFps = 0,
    Balanced = 1,
    Fidelity = 2,
    MultiCoreHC = 3,
    Custom = 4
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }

    float length_sq() const noexcept { return x * x + y * y + z * z; }
};

struct AABB {
    Vec3 min{};
    Vec3 max{};
};

struct CpuSnapshot {
    uint32_t logical_count = 0;
    float total_usage_pct = 0.0f;
    std::array<float, kMaxLogicalCpus> core_usage_pct{};
    double timestamp_sec = 0.0;
};

struct FrameTelemetry {
    float frame_time_ms = 0.0f;
    float avg_frame_time_ms = 0.0f;
    float p95_frame_time_ms = 0.0f;
    float fps = 0.0f;
    float apply_budget_used_ms = 0.0f;
    uint32_t commands_applied = 0;
    uint32_t commands_queued = 0;
    uint32_t units_tracked = 0;
    uint32_t units_culled = 0;
    uint32_t groups_simulated = 0;
    uint32_t groups_suspended = 0;
    float current_view_distance = 1600.0f;
    float current_object_distance = 1200.0f;
    ProcessRole role = ProcessRole::Unknown;
};

inline const char* role_to_string(ProcessRole r) noexcept {
    switch (r) {
        case ProcessRole::ClientSP: return "ClientSP";
        case ProcessRole::ClientMP: return "ClientMP";
        case ProcessRole::HostLAN: return "HostLAN";
        case ProcessRole::DedicatedServer: return "DedicatedServer";
        case ProcessRole::HeadlessClient: return "HeadlessClient";
        default: return "Unknown";
    }
}

inline const char* preset_to_string(PresetId p) noexcept {
    switch (p) {
        case PresetId::MaxFps: return "MaxFPS";
        case PresetId::Balanced: return "Balanced";
        case PresetId::Fidelity: return "Fidelity";
        case PresetId::MultiCoreHC: return "MultiCoreHC";
        case PresetId::Custom: return "Custom";
        default: return "Balanced";
    }
}

} // namespace a3perf
