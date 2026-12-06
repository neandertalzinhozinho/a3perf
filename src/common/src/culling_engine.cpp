#include "a3perf/culling_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <shared_mutex>

namespace a3perf {

// ---------------------------------------------------------------------------
// HeightmapCache
// ---------------------------------------------------------------------------
void HeightmapCache::clear() {
    std::unique_lock<std::shared_mutex> lk(mutex_);
    heights_.clear();
}

void HeightmapCache::set_sample(int32_t gx, int32_t gy, float height_asl) {
    std::unique_lock<std::shared_mutex> lk(mutex_);
    heights_[pack_key(gx, gy)] = height_asl;
}

bool HeightmapCache::has_sample(int32_t gx, int32_t gy) const {
    std::shared_lock<std::shared_mutex> lk(mutex_);
    return heights_.find(pack_key(gx, gy)) != heights_.end();
}

size_t HeightmapCache::sample_count() const {
    std::shared_lock<std::shared_mutex> lk(mutex_);
    return heights_.size();
}

bool HeightmapCache::sample_height(float world_x, float world_y, float& out_z) const {
    const float fx = world_x / cell_size_;
    const float fy = world_y / cell_size_;
    const int32_t gx = static_cast<int32_t>(std::floor(fx));
    const int32_t gy = static_cast<int32_t>(std::floor(fy));
    const float tx = fx - static_cast<float>(gx);
    const float ty = fy - static_cast<float>(gy);

    std::shared_lock<std::shared_mutex> lk(mutex_);
    const auto it00 = heights_.find(pack_key(gx, gy));
    if (it00 == heights_.end()) return false;

    const auto it10 = heights_.find(pack_key(gx + 1, gy));
    const auto it01 = heights_.find(pack_key(gx, gy + 1));
    const auto it11 = heights_.find(pack_key(gx + 1, gy + 1));

    if (it10 == heights_.end() || it01 == heights_.end() || it11 == heights_.end()) {
        out_z = it00->second;
        return true;
    }

    const float h0 = it00->second * (1.0f - tx) + it10->second * tx;
    const float h1 = it01->second * (1.0f - tx) + it11->second * tx;
    out_z = h0 * (1.0f - ty) + h1 * ty;
    return true;
}

bool HeightmapCache::is_segment_occluded(const Vec3& a, const Vec3& b, float step_m, float clearance_m) const {
    const Vec3 diff = b - a;
    const float dist = std::sqrt(diff.length_sq());
    if (dist <= step_m * 2.0f) return false;

    const float inv_dist = 1.0f / dist;
    const float step = std::max(4.0f, step_m);
    const float start_d = step;
    const float end_d = dist - step;

    std::shared_lock<std::shared_mutex> lk(mutex_);
    if (heights_.empty()) return false;

    for (float d = start_d; d < end_d; d += step) {
        const float t = d * inv_dist;
        const float wx = a.x + diff.x * t;
        const float wy = a.y + diff.y * t;
        const float wz = a.z + diff.z * t;

        const float fx = wx / cell_size_;
        const float fy = wy / cell_size_;
        const int32_t gx = static_cast<int32_t>(std::floor(fx));
        const int32_t gy = static_cast<int32_t>(std::floor(fy));

        const auto it00 = heights_.find(pack_key(gx, gy));
        if (it00 == heights_.end()) continue;

        float terrain_z = it00->second;
        const auto it10 = heights_.find(pack_key(gx + 1, gy));
        const auto it01 = heights_.find(pack_key(gx, gy + 1));
        const auto it11 = heights_.find(pack_key(gx + 1, gy + 1));
        if (it10 != heights_.end() && it01 != heights_.end() && it11 != heights_.end()) {
            const float tx = fx - static_cast<float>(gx);
            const float ty = fy - static_cast<float>(gy);
            const float h0 = it00->second * (1.0f - tx) + it10->second * tx;
            const float h1 = it01->second * (1.0f - tx) + it11->second * tx;
            terrain_z = h0 * (1.0f - ty) + h1 * ty;
        }

        if (terrain_z > (wz + clearance_m)) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// OccluderGrid
// ---------------------------------------------------------------------------
void OccluderGrid::rebuild(std::vector<AABB> boxes) {
    std::unordered_map<uint64_t, std::vector<uint32_t>> new_cells;
    for (uint32_t idx = 0; idx < static_cast<uint32_t>(boxes.size()); ++idx) {
        const auto& b = boxes[idx];
        const int32_t min_cx = static_cast<int32_t>(std::floor(b.min.x / cell_size_));
        const int32_t max_cx = static_cast<int32_t>(std::floor(b.max.x / cell_size_));
        const int32_t min_cy = static_cast<int32_t>(std::floor(b.min.y / cell_size_));
        const int32_t max_cy = static_cast<int32_t>(std::floor(b.max.y / cell_size_));

        for (int32_t cy = min_cy; cy <= max_cy; ++cy) {
            for (int32_t cx = min_cx; cx <= max_cx; ++cx) {
                new_cells[pack_key(cx, cy)].push_back(idx);
            }
        }
    }

    std::unique_lock<std::shared_mutex> lk(mutex_);
    boxes_ = std::move(boxes);
    cells_ = std::move(new_cells);
}

void OccluderGrid::clear() {
    std::unique_lock<std::shared_mutex> lk(mutex_);
    boxes_.clear();
    cells_.clear();
}

size_t OccluderGrid::box_count() const {
    std::shared_lock<std::shared_mutex> lk(mutex_);
    return boxes_.size();
}

bool OccluderGrid::ray_intersects_aabb(
    const Vec3& origin, const Vec3& inv_dir, float t_min, float t_max, const AABB& box) noexcept {

    const float tx1 = (box.min.x - origin.x) * inv_dir.x;
    const float tx2 = (box.max.x - origin.x) * inv_dir.x;
    t_min = std::max(t_min, std::min(tx1, tx2));
    t_max = std::min(t_max, std::max(tx1, tx2));

    const float ty1 = (box.min.y - origin.y) * inv_dir.y;
    const float ty2 = (box.max.y - origin.y) * inv_dir.y;
    t_min = std::max(t_min, std::min(ty1, ty2));
    t_max = std::min(t_max, std::max(ty1, ty2));

    const float tz1 = (box.min.z - origin.z) * inv_dir.z;
    const float tz2 = (box.max.z - origin.z) * inv_dir.z;
    t_min = std::max(t_min, std::min(tz1, tz2));
    t_max = std::min(t_max, std::max(tz1, tz2));

    return t_max >= std::max(t_min, 0.0f);
}

bool OccluderGrid::is_segment_occluded(const Vec3& a, const Vec3& b, float end_margin_m) const {
    std::shared_lock<std::shared_mutex> lk(mutex_);
    if (boxes_.empty()) return false;

    const Vec3 diff = b - a;
    const float dist = std::sqrt(diff.length_sq());
    if (dist <= end_margin_m + 2.0f) return false;

    const float inv_dist = 1.0f / dist;
    const Vec3 dir = diff * inv_dist;
    const auto safe_inv = [](float v) noexcept -> float {
        return (std::fabs(v) > 1e-7f) ? (1.0f / v) : 1e30f;
    };
    const Vec3 inv_dir{safe_inv(dir.x), safe_inv(dir.y), safe_inv(dir.z)};
    const float max_t = dist - end_margin_m;

    // Walk 2D grid cells along segment using coarse sampling of cell_size_ * 0.5
    const float walk_step = cell_size_ * 0.5f;
    int32_t last_cx = std::numeric_limits<int32_t>::min();
    int32_t last_cy = std::numeric_limits<int32_t>::min();

    for (float d = 1.0f; d < max_t; d += walk_step) {
        const float wx = a.x + dir.x * d;
        const float wy = a.y + dir.y * d;
        const int32_t cx = static_cast<int32_t>(std::floor(wx / cell_size_));
        const int32_t cy = static_cast<int32_t>(std::floor(wy / cell_size_));
        if (cx == last_cx && cy == last_cy) continue;
        last_cx = cx;
        last_cy = cy;

        const auto it = cells_.find(pack_key(cx, cy));
        if (it == cells_.end()) continue;
        for (uint32_t box_idx : it->second) {
            if (ray_intersects_aabb(a, inv_dir, 1.0f, max_t, boxes_[box_idx])) {
                return true;
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// CullingEngine
// ---------------------------------------------------------------------------
void CullingEngine::reset() {
    heightmap_.clear();
    occluders_.clear();
    states_.clear();
    eval_epoch_ = 0;
}

CullEvalResult CullingEngine::evaluate_parallel(
    WorkerPool& pool,
    const CameraSnapshot& camera,
    const std::vector<CullUnitInput>& units,
    const CullingParams& params) {

    const auto t0 = std::chrono::steady_clock::now();
    CullEvalResult res{};
    res.total_tracked = static_cast<uint32_t>(units.size());
    ++eval_epoch_;

    if (units.empty()) {
        states_.clear();
        return res;
    }

    const float min_safe_sq = params.min_safe_dist_m * params.min_safe_dist_m;
    const float alert_safe_sq = (params.min_safe_dist_m * 2.0f) * (params.min_safe_dist_m * 2.0f);
    const float max_dist_sq = params.max_dist_m * params.max_dist_m;

    // 1. Parallel occlusion classification across WorkerPool
    std::vector<uint8_t> occluded_flags(units.size(), 0);
    pool.parallel_for(units.size(), 32, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const auto& u = units[i];
            if (u.is_player) {
                occluded_flags[i] = 0;
                continue;
            }

            const Vec3 target_eye{u.pos.x, u.pos.y, u.pos.z + params.unit_eye_height_m};
            const Vec3 delta = target_eye - camera.pos;
            const float d2 = delta.length_sq();

            if (d2 <= min_safe_sq) {
                occluded_flags[i] = 0;
                continue;
            }
            if (u.combat_alert && d2 <= alert_safe_sq) {
                occluded_flags[i] = 0;
                continue;
            }
            if (d2 > max_dist_sq) {
                occluded_flags[i] = 1;
                continue;
            }

            bool hidden = heightmap_.is_segment_occluded(camera.pos, target_eye, params.ray_step_m, 1.5f);
            if (!hidden) {
                hidden = occluders_.is_segment_occluded(camera.pos, target_eye, 1.5f);
            }
            occluded_flags[i] = hidden ? 1 : 0;
        }
    });

    // 2. Apply asymmetric hysteresis & emit minimal state-change diffs
    const uint32_t hyst = std::max(1u, params.hysteresis_frames);
    res.diffs.reserve(64);

    for (size_t i = 0; i < units.size(); ++i) {
        const uint64_t uid = units[i].id;
        auto& st = states_[uid];
        st.last_seen_epoch = eval_epoch_;

        if (occluded_flags[i] != 0) {
            if (st.consecutive_occluded < hyst) {
                ++st.consecutive_occluded;
            }
            if (!st.currently_hidden && st.consecutive_occluded >= hyst) {
                st.currently_hidden = true;
                res.diffs.push_back({uid, true});
            }
        } else {
            st.consecutive_occluded = 0;
            if (st.currently_hidden) {
                // Immediate unhide on first visible frame -> zero late pop-in!
                st.currently_hidden = false;
                res.diffs.push_back({uid, false});
            }
        }

        if (st.currently_hidden) {
            ++res.total_hidden;
        }
    }

    // 3. Prune vanished/dead unit IDs periodically to guarantee zero unbounded growth
    if ((eval_epoch_ % 16) == 0) {
        for (auto it = states_.begin(); it != states_.end();) {
            if (it->second.last_seen_epoch != eval_epoch_) {
                it = states_.erase(it);
            } else {
                ++it;
            }
        }
    }

    res.worker_elapsed_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    return res;
}

std::vector<CullDiffCommand> CullingEngine::unhide_all() {
    std::vector<CullDiffCommand> out;
    for (auto& [uid, st] : states_) {
        if (st.currently_hidden) {
            out.push_back({uid, false});
            st.currently_hidden = false;
        }
        st.consecutive_occluded = 0;
    }
    return out;
}

} // namespace a3perf
