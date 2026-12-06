#pragma once

#include "a3perf/job_system.hpp"
#include "a3perf/types.hpp"

#include <cstdint>
#include <vector>

namespace a3perf {

struct IndexedPoint {
    uint32_t index = 0;
    Vec3 pos{};
};

struct RankedPoint {
    uint32_t index = 0;
    float dist_sq = 0.0f;
};

struct HotspotCluster {
    int32_t cell_x = 0;
    int32_t cell_y = 0;
    Vec3 centroid{};
    uint32_t count = 0;
};

// High-throughput C++20 parallel spatial kernels replacing heavy SQF forEach / BIS_fnc_sortBy loops.
class SpatialOffload {
public:
    // Returns indices of points whose 2D distance to `origin` is <= radius_m.
    static std::vector<uint32_t> filter_within_radius_parallel(
        WorkerPool& pool,
        const Vec3& origin,
        const std::vector<IndexedPoint>& points,
        float radius_m);

    // Returns the K nearest points (by 3D distance squared) sorted ascending.
    static std::vector<RankedPoint> nearest_k_parallel(
        WorkerPool& pool,
        const Vec3& origin,
        const std::vector<IndexedPoint>& points,
        size_t k);

    // For each query point, computes minimum 2D distance to any point in `targets`.
    static std::vector<float> batch_min_distance_parallel(
        WorkerPool& pool,
        const std::vector<Vec3>& queries,
        const std::vector<Vec3>& targets);

    // Clusters points on a 2D grid and returns cells sorted descending by entity count.
    static std::vector<HotspotCluster> cluster_density(
        const std::vector<Vec3>& points,
        float cell_size_m);
};

} // namespace a3perf
