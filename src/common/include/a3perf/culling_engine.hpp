#pragma once

#include "a3perf/job_system.hpp"
#include "a3perf/types.hpp"

#include <cstdint>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace a3perf {

class HeightmapCache {
public:
    explicit HeightmapCache(float cell_size_m = 25.0f) noexcept
        : cell_size_(cell_size_m > 1.0f ? cell_size_m : 25.0f) {}

    void clear();
    void set_sample(int32_t gx, int32_t gy, float height_asl);
    bool has_sample(int32_t gx, int32_t gy) const;
    size_t sample_count() const;

    float cell_size() const noexcept { return cell_size_; }

    // Bilinearly interpolates cached terrain height ASL. Returns false if cell not yet sampled.
    bool sample_height(float world_x, float world_y, float& out_z) const;

    // Returns true if cached terrain rises above segment a->b by at least clearance_m.
    bool is_segment_occluded(const Vec3& a, const Vec3& b, float step_m, float clearance_m = 1.5f) const;

private:
    static uint64_t pack_key(int32_t gx, int32_t gy) noexcept {
        return (static_cast<uint64_t>(static_cast<uint32_t>(gx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(gy));
    }

    float cell_size_ = 25.0f;
    mutable std::shared_mutex mutex_;
    std::unordered_map<uint64_t, float> heights_;
};

class OccluderGrid {
public:
    explicit OccluderGrid(float cell_size_m = 64.0f) noexcept
        : cell_size_(cell_size_m > 4.0f ? cell_size_m : 64.0f) {}

    void rebuild(std::vector<AABB> boxes);
    void clear();
    size_t box_count() const;

    // Tests if segment a->b hits any building AABB before (length - end_margin_m).
    bool is_segment_occluded(const Vec3& a, const Vec3& b, float end_margin_m = 1.5f) const;

    static bool ray_intersects_aabb(
        const Vec3& origin, const Vec3& inv_dir, float t_min, float t_max, const AABB& box) noexcept;

private:
    static uint64_t pack_key(int32_t cx, int32_t cy) noexcept {
        return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(cy));
    }

    float cell_size_ = 64.0f;
    mutable std::shared_mutex mutex_;
    std::vector<AABB> boxes_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells_;
};

struct CameraSnapshot {
    Vec3 pos{};
};

struct CullUnitInput {
    uint64_t id = 0;
    Vec3 pos{};
    bool is_player = false;
    bool in_vehicle = false;
    bool combat_alert = false;
};

struct CullingParams {
    float min_safe_dist_m = 120.0f;
    float max_dist_m = 1400.0f;
    uint32_t hysteresis_frames = 8;
    float ray_step_m = 12.0f;
    float unit_eye_height_m = 1.65f;
};

struct CullDiffCommand {
    uint64_t id = 0;
    bool should_hide = false;
};

struct CullEvalResult {
    std::vector<CullDiffCommand> diffs;
    uint32_t total_tracked = 0;
    uint32_t total_hidden = 0;
    float worker_elapsed_ms = 0.0f;
};

class CullingEngine {
public:
    void reset();

    HeightmapCache& heightmap() noexcept { return heightmap_; }
    OccluderGrid& occluders() noexcept { return occluders_; }

    // Evaluates occlusion in parallel across WorkerPool and computes asymmetric-hysteresis state diffs.
    CullEvalResult evaluate_parallel(
        WorkerPool& pool,
        const CameraSnapshot& camera,
        const std::vector<CullUnitInput>& units,
        const CullingParams& params);

    // Returns diff commands to unhide every currently hidden unit and resets state.
    std::vector<CullDiffCommand> unhide_all();

    size_t tracked_state_count() const noexcept { return states_.size(); }

private:
    struct UnitState {
        bool currently_hidden = false;
        uint32_t consecutive_occluded = 0;
        uint64_t last_seen_epoch = 0;
    };

    HeightmapCache heightmap_{25.0f};
    OccluderGrid occluders_{64.0f};
    std::unordered_map<uint64_t, UnitState> states_;
    uint64_t eval_epoch_ = 0;
};

} // namespace a3perf
