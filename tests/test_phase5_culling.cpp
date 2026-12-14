#include "a3perf/culling_engine.hpp"
#include "a3perf/job_system.hpp"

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
    pool.start(12);
    WorkerPool serial;
    CullingEngine reference;

    CullingEngine engine;

    // 1. Build synthetic heightmap: flat at z=10m, with a hill ridge peaking at y=250 (75m)
    //    and smooth slopes at y=225 and y=275 (40m) so a unit on the peak is genuinely visible from (0,0,12).
    auto& hm = engine.heightmap();
    for (int32_t gy = -4; gy <= 32; ++gy) {
        for (int32_t gx = -16; gx <= 16; ++gx) {
            const float wy = static_cast<float>(gy) * hm.cell_size();
            float h = 10.0f;
            if (std::fabs(wy - 250.0f) < 1.0f) {
                h = 75.0f;
            } else if (std::fabs(wy - 225.0f) < 1.0f || std::fabs(wy - 275.0f) < 1.0f) {
                h = 40.0f;
            }
            hm.set_sample(gx, gy, h);
            reference.heightmap().set_sample(gx, gy, h);
        }
    }

    // 2. Build building AABB wall at x in [-15..15], y in [145..160], z in [10..32]
    std::vector<AABB> buildings;
    buildings.push_back({{-15.0f, 145.0f, 10.0f}, {15.0f, 160.0f, 32.0f}});
    reference.occluders().rebuild(buildings);
    engine.occluders().rebuild(std::move(buildings));

    const CameraSnapshot cam{{0.0f, 0.0f, 12.0f}};
    CullingParams params{};
    params.min_safe_dist_m = 100.0f;
    params.max_dist_m = 1000.0f;
    params.hysteresis_frames = 4;
    params.ray_step_m = 10.0f;

    // Test units:
    // ID 1: Player (always visible)
    // ID 2: Close unit at y=80 (within min_safe_dist_m -> always visible)
    // ID 3: Behind building wall at (0, 190, 10) -> occluded by AABB
    // ID 4: Flanking building wall at (40, 190, 10) -> visible
    // ID 5: Behind mountain ridge at (0, 420, 10) -> occluded by heightmap
    // ID 6: On top of mountain ridge at (0, 250, 75) -> visible
    // ID 7: Far unit beyond max_dist_m at (0, 1300, 10) -> distance culled
    std::vector<CullUnitInput> units = {
        {1, {0.0f, 500.0f, 10.0f}, true,  false, false},
        {2, {0.0f,  80.0f, 10.0f}, false, false, false},
        {3, {0.0f, 190.0f, 10.0f}, false, false, false},
        {4, {40.0f,190.0f, 10.0f}, false, false, false},
        {5, {0.0f, 420.0f, 10.0f}, false, false, false},
        {6, {0.0f, 250.0f, 75.0f}, false, false, false},
        {7, {0.0f,1300.0f, 10.0f}, false, false, false},
    };

    // Frames 1..3: hysteresis should NOT hide yet!
    for (int f = 1; f <= 3; ++f) {
        const auto r = engine.evaluate_parallel(pool, cam, units, params);
        if (!r.diffs.empty() || r.total_hidden != 0) {
            return fail("Hysteresis hid units prematurely before hysteresis_frames");
        }
    }

    // Frame 4: IDs 3, 5, 7 must now emit hide diffs
    const auto r4 = engine.evaluate_parallel(pool, cam, units, params);
    std::printf("[INFO] Frame 4 diffs=%zu total_hidden=%u\n", r4.diffs.size(), r4.total_hidden);
    if (r4.total_hidden != 3 || r4.diffs.size() != 3) {
        return fail("Expected exactly 3 units hidden (building, terrain, distance) on frame 4");
    }
    for (const auto& d : r4.diffs) {
        if (!d.should_hide || (d.id != 3 && d.id != 5 && d.id != 7)) {
            return fail("Unexpected unit ID in hide diff list");
        }
    }

    // Frame 5: Steady state -> zero diffs emitted!
    const auto r5 = engine.evaluate_parallel(pool, cam, units, params);
    if (!r5.diffs.empty()) {
        return fail("Expected zero diffs on steady-state frame");
    }

    // Frame 6: Move unit 3 out from behind the building -> MUST unhide immediately on 1st visible frame!
    units[2].pos = {35.0f, 190.0f, 10.0f};
    const auto r6 = engine.evaluate_parallel(pool, cam, units, params);
    if (r6.diffs.size() != 1 || r6.diffs[0].id != 3 || r6.diffs[0].should_hide != false) {
        return fail("Expected immediate unhide diff for unit 3 on first visible frame");
    }

    // 3. Parallel performance & memory pruning stress test with 600 units
    std::vector<CullUnitInput> stress_units;
    stress_units.reserve(600);
    for (uint64_t i = 0; i < 600; ++i) {
        const float angle = static_cast<float>(i) * 0.13f;
        const float dist = 130.0f + static_cast<float>(i % 40) * 28.0f;
        stress_units.push_back({1000 + i, {std::cos(angle) * dist, std::fabs(std::sin(angle)) * dist, 10.0f},
                                false, false, false});
    }

    // Warm up and time 10 parallel evaluations of 600 units
    float best_ms = 999.0f;
    for (int iter = 0; iter < 10; ++iter) {
        const auto sr = engine.evaluate_parallel(pool, cam, stress_units, params);
        const auto expected = reference.evaluate_parallel(serial, cam, stress_units, params);
        if (sr.total_hidden != expected.total_hidden || sr.diffs.size() != expected.diffs.size() ||
            (iter == 3 && expected.diffs.empty())) return fail("parallel visibility count mismatch");
        for (size_t i = 0; i < sr.diffs.size(); ++i) {
            if (sr.diffs[i].id != expected.diffs[i].id ||
                sr.diffs[i].should_hide != expected.diffs[i].should_hide)
                return fail("visibility command order mismatch");
        }
        if (sr.worker_elapsed_ms < best_ms) best_ms = sr.worker_elapsed_ms;
    }
    std::printf("[INFO] 600-unit parallel occlusion best time: %.3f ms\n", best_ms);
    if (best_ms > 5.0f) {
        return fail("600-unit parallel occlusion took too long (> 5ms)");
    }

    // Verify pruning removes stale IDs after 16 epochs
    for (int iter = 0; iter < 17; ++iter) {
        engine.evaluate_parallel(pool, cam, units, params);
    }
    if (engine.tracked_state_count() != units.size()) {
        return fail("Stale unit culling states were not pruned");
    }

    pool.stop();
    std::printf("[PASS] Phase 5 Terrain + AABB Culling, Asymmetric Hysteresis, and 600-Unit Parallel Perf tests passed!\n");
    return 0;
}
