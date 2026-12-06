#include "a3perf/spatial_offload.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace a3perf {

std::vector<uint32_t> SpatialOffload::filter_within_radius_parallel(
    WorkerPool& pool,
    const Vec3& origin,
    const std::vector<IndexedPoint>& points,
    float radius_m) {

    const size_t n = points.size();
    if (n == 0 || radius_m < 0.0f) return {};

    const float r2 = radius_m * radius_m;
    std::vector<uint8_t> keep(n, 0);

    pool.parallel_for(n, 128, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const float dx = points[i].pos.x - origin.x;
            const float dy = points[i].pos.y - origin.y;
            if ((dx * dx + dy * dy) <= r2) {
                keep[i] = 1;
            }
        }
    });

    std::vector<uint32_t> out;
    out.reserve(n / 4);
    for (size_t i = 0; i < n; ++i) {
        if (keep[i]) out.push_back(points[i].index);
    }
    return out;
}

std::vector<RankedPoint> SpatialOffload::nearest_k_parallel(
    WorkerPool& pool,
    const Vec3& origin,
    const std::vector<IndexedPoint>& points,
    size_t k) {

    const size_t n = points.size();
    if (n == 0 || k == 0) return {};

    std::vector<RankedPoint> ranked(n);
    pool.parallel_for(n, 128, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const float dx = points[i].pos.x - origin.x;
            const float dy = points[i].pos.y - origin.y;
            const float dz = points[i].pos.z - origin.z;
            ranked[i] = {points[i].index, dx * dx + dy * dy + dz * dz};
        }
    });

    const size_t clamped_k = std::min(k, n);
    auto cmp = [](const RankedPoint& a, const RankedPoint& b) {
        if (a.dist_sq != b.dist_sq) return a.dist_sq < b.dist_sq;
        return a.index < b.index;
    };

    if (clamped_k < n) {
        std::nth_element(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(clamped_k), ranked.end(), cmp);
        ranked.resize(clamped_k);
    }
    std::sort(ranked.begin(), ranked.end(), cmp);
    return ranked;
}

std::vector<float> SpatialOffload::batch_min_distance_parallel(
    WorkerPool& pool,
    const std::vector<Vec3>& queries,
    const std::vector<Vec3>& targets) {

    const size_t qn = queries.size();
    if (qn == 0) return {};
    if (targets.empty()) return std::vector<float>(qn, std::numeric_limits<float>::infinity());

    std::vector<float> out(qn, 0.0f);
    pool.parallel_for(qn, 32, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const Vec3 q = queries[i];
            float best_d2 = std::numeric_limits<float>::max();
            for (const auto& t : targets) {
                const float dx = q.x - t.x;
                const float dy = q.y - t.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) best_d2 = d2;
            }
            out[i] = std::sqrt(best_d2);
        }
    });
    return out;
}

std::vector<HotspotCluster> SpatialOffload::cluster_density(
    const std::vector<Vec3>& points,
    float cell_size_m) {

    if (points.empty()) return {};
    const float cs = std::max(10.0f, cell_size_m);

    struct Accum {
        int32_t cx = 0;
        int32_t cy = 0;
        double sx = 0.0;
        double sy = 0.0;
        double sz = 0.0;
        uint32_t cnt = 0;
    };

    std::unordered_map<uint64_t, Accum> map;
    map.reserve(points.size() / 4 + 8);

    for (const auto& p : points) {
        const int32_t cx = static_cast<int32_t>(std::floor(p.x / cs));
        const int32_t cy = static_cast<int32_t>(std::floor(p.y / cs));
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
                             static_cast<uint64_t>(static_cast<uint32_t>(cy));
        auto& a = map[key];
        a.cx = cx;
        a.cy = cy;
        a.sx += p.x;
        a.sy += p.y;
        a.sz += p.z;
        ++a.cnt;
    }

    std::vector<HotspotCluster> clusters;
    clusters.reserve(map.size());
    for (const auto& [k, a] : map) {
        const double inv = 1.0 / static_cast<double>(a.cnt);
        clusters.push_back({
            a.cx, a.cy,
            {static_cast<float>(a.sx * inv), static_cast<float>(a.sy * inv), static_cast<float>(a.sz * inv)},
            a.cnt
        });
    }

    std::sort(clusters.begin(), clusters.end(), [](const HotspotCluster& a, const HotspotCluster& b) {
        return a.count > b.count;
    });
    return clusters;
}

} // namespace a3perf
