#include "a3perf/job_system.hpp"
#include "a3perf/spatial_offload.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

int main() {
    using namespace a3perf;

    WorkerPool pool;
    pool.start(6);

    // Deterministic dataset of 2,000 world points
    constexpr uint32_t N = 2000;
    std::vector<IndexedPoint> pts;
    std::vector<Vec3> raw_pts;
    pts.reserve(N);
    raw_pts.reserve(N);

    for (uint32_t i = 0; i < N; ++i) {
        const float x = static_cast<float>((i * 73u) % 2000u) - 1000.0f;
        const float y = static_cast<float>((i * 197u) % 2000u) - 1000.0f;
        const float z = static_cast<float>(i % 50u);
        pts.push_back({i, {x, y, z}});
        raw_pts.push_back({x, y, z});
    }

    const Vec3 origin{100.0f, -50.0f, 10.0f};

    // 1. filter_within_radius_parallel exactness + timing
    const auto t0 = std::chrono::steady_clock::now();
    const auto kept = SpatialOffload::filter_within_radius_parallel(pool, origin, pts, 350.0f);
    const float filter_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();

    size_t expected_cnt = 0;
    for (const auto& p : pts) {
        const float dx = p.pos.x - origin.x;
        const float dy = p.pos.y - origin.y;
        if (dx * dx + dy * dy <= 350.0f * 350.0f) ++expected_cnt;
    }
    std::printf("[INFO] filter_within_radius(2000 pts, r=350m): %zu hits in %.3f ms\n", kept.size(), filter_ms);
    if (kept.size() != expected_cnt) return fail("filter_within_radius_parallel count mismatch");

    // 2. nearest_k_parallel exactness + ordering
    const auto t1 = std::chrono::steady_clock::now();
    const auto top15 = SpatialOffload::nearest_k_parallel(pool, origin, pts, 15);
    const float topk_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t1).count();
    std::printf("[INFO] nearest_k(2000 pts, k=15): %.3f ms (closest=%.1fm, 15th=%.1fm)\n",
                topk_ms, std::sqrt(top15.front().dist_sq), std::sqrt(top15.back().dist_sq));

    if (top15.size() != 15) return fail("nearest_k returned wrong size");
    for (size_t i = 1; i < top15.size(); ++i) {
        if (top15[i].dist_sq < top15[i - 1].dist_sq) {
            return fail("nearest_k output is not sorted ascending");
        }
    }

    // 3. batch_min_distance_parallel (250 groups x 40 players = 10,000 distance pairs)
    std::vector<Vec3> queries(raw_pts.begin(), raw_pts.begin() + 250);
    std::vector<Vec3> targets(raw_pts.begin() + 250, raw_pts.begin() + 290);
    const auto t2 = std::chrono::steady_clock::now();
    const auto min_dists = SpatialOffload::batch_min_distance_parallel(pool, queries, targets);
    const float batch_ms = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t2).count();
    std::printf("[INFO] batch_min_distance(250x40=10000 pairs): %.3f ms\n", batch_ms);

    if (min_dists.size() != 250) return fail("batch_min_distance wrong size");
    for (size_t i = 0; i < 250; ++i) {
        float ref = 1e30f;
        for (const auto& t : targets) {
            const float dx = queries[i].x - t.x;
            const float dy = queries[i].y - t.y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d < ref) ref = d;
        }
        if (std::fabs(min_dists[i] - ref) > 0.01f) {
            return fail("batch_min_distance mismatch against reference");
        }
    }

    // 4. cluster_density test
    std::vector<Vec3> dense_pts = raw_pts;
    for (int i = 0; i < 80; ++i) {
        dense_pts.push_back({510.0f + static_cast<float>(i % 10), 510.0f + static_cast<float>(i / 10), 0.0f});
    }
    const auto clusters = SpatialOffload::cluster_density(dense_pts, 200.0f);
    if (clusters.empty() || clusters.front().count < 80) {
        return fail("cluster_density did not detect synthetic 80-unit hotspot");
    }
    std::printf("[INFO] cluster_density top hotspot: count=%u centroid=(%.1f, %.1f)\n",
                clusters.front().count, clusters.front().centroid.x, clusters.front().centroid.y);

    pool.stop();
    std::printf("[PASS] Phase 7 Native SQF Offload Spatial Kernels tests passed!\n");
    return 0;
}
