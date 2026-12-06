#include "a3perf/dyn_sim_engine.hpp"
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
    pool.start(4);

    // 1. Dynamic Simulation evaluator test
    {
        DynSimEngine engine;
        const std::vector<Vec3> viewers = {{0.0f, 0.0f, 0.0f}};
        DynSimParams params{};
        params.infantry_dist_m = 900.0f;
        params.vehicle_dist_m = 1500.0f;
        params.air_dist_m = 3000.0f;
        params.hysteresis_margin_m = 100.0f;
        params.combat_grace_sec = 30.0;
        params.now_sec = 100.0;

        // ID 1: Player group at 2000m (NEVER suspended)
        // ID 2: Infantry at 950m (within radius + hysteresis 1000m -> stays active)
        // ID 3: Infantry at 1150m (beyond 1000m -> suspended)
        // ID 4: Infantry at 1200m IN COMBAT (protected by combat grace!)
        // ID 5: Vehicle at 1400m (within 1500m -> active)
        // ID 6: Vehicle at 1800m (beyond 1600m -> suspended)
        // ID 7: Air at 2500m (within 3000m -> active)
        std::vector<DynSimEntityInput> entities = {
            {1, {2000.0f, 0.0f, 0.0f}, false, false, true,  false},
            {2, { 950.0f, 0.0f, 0.0f}, false, false, false, false},
            {3, {1150.0f, 0.0f, 0.0f}, false, false, false, false},
            {4, {1200.0f, 0.0f, 0.0f}, false, false, false, true },
            {5, {1400.0f, 0.0f, 0.0f}, true,  false, false, false},
            {6, {1800.0f, 0.0f, 0.0f}, true,  false, false, false},
            {7, {2500.0f, 0.0f, 0.0f}, true,  true,  false, false},
        };

        const auto r1 = engine.evaluate_parallel(pool, viewers, entities, params);
        std::printf("[INFO] DynSim eval #1: simulated=%u suspended=%u diffs=%zu\n",
                    r1.simulated_count, r1.suspended_count, r1.diffs.size());
        if (r1.simulated_count != 5 || r1.suspended_count != 2 || r1.diffs.size() != 2) {
            return fail("Expected 5 active and 2 suspended entities on eval #1");
        }

        // Entity 4 stops combat, but still within 30s grace (now=115s -> must stay active)
        entities[3].in_combat = false;
        params.now_sec = 115.0;
        const auto r2 = engine.evaluate_parallel(pool, viewers, entities, params);
        if (!r2.diffs.empty() || r2.suspended_count != 2) {
            return fail("Combat grace period was not respected");
        }

        // After grace expires (now=135s), entity 4 should now suspend!
        params.now_sec = 135.0;
        const auto r3 = engine.evaluate_parallel(pool, viewers, entities, params);
        if (r3.diffs.size() != 1 || r3.diffs[0].id != 4 || r3.diffs[0].enable_simulation != false) {
            return fail("Expected entity 4 to suspend after combat grace expired");
        }

        // Move suspended entity 3 into 880m -> must wake immediately!
        entities[2].pos = {880.0f, 0.0f, 0.0f};
        const auto r4 = engine.evaluate_parallel(pool, viewers, entities, params);
        if (r4.diffs.size() != 1 || r4.diffs[0].id != 3 || r4.diffs[0].enable_simulation != true) {
            return fail("Suspended entity 3 did not wake up when approaching within infantry radius");
        }
    }

    // 2. AutoViewDistanceController spike, deadband, and smooth recovery test
    {
        AutoViewDistanceController ctrl;
        ctrl.reset(2000.0f);

        AutoVdParams p{};
        p.target_fps = 60.0f; // 16.67ms target
        p.min_view_distance = 800.0f;
        p.max_view_distance = 2600.0f;
        p.object_distance_ratio = 0.75f;

        // Simulate heavy combat spike: 32ms avg, 38ms p95 -> must smoothly reduce VD
        float vd_after_spike = 2000.0f;
        for (int i = 0; i < 12; ++i) {
            const auto out = ctrl.update(32.0f, 38.0f, p);
            vd_after_spike = out.view_distance;
        }
        std::printf("[INFO] AutoVD after 12 spike ticks (32ms): VD=%.0fm Obj=%.0fm\n",
                    vd_after_spike, ctrl.current_object_distance());
        if (vd_after_spike >= 1300.0f || vd_after_spike < p.min_view_distance) {
            return fail("AutoVD did not reduce sufficiently under heavy spike");
        }

        // Settle inside deadband (~16.6ms) -> should stop changing!
        int changes_in_deadband = 0;
        for (int i = 0; i < 15; ++i) {
            const auto out = ctrl.update(16.6f, 17.0f, p);
            if (i >= 5 && out.changed) ++changes_in_deadband;
        }
        if (changes_in_deadband != 0) {
            return fail("AutoVD oscillated while frame time was stable inside deadband");
        }

        // Simulate light scene (10ms) -> must smoothly recover upward toward max_view_distance
        float vd_after_recover = vd_after_spike;
        for (int i = 0; i < 20; ++i) {
            const auto out = ctrl.update(10.0f, 11.0f, p);
            vd_after_recover = out.view_distance;
        }
        std::printf("[INFO] AutoVD after 20 light ticks (10ms): VD=%.0fm Obj=%.0fm\n",
                    vd_after_recover, ctrl.current_object_distance());
        if (vd_after_recover <= vd_after_spike + 200.0f || vd_after_recover > p.max_view_distance) {
            return fail("AutoVD did not smoothly recover under light frame times");
        }
    }

    pool.stop();
    std::printf("[PASS] Phase 6 Dynamic Simulation and Auto View Distance tests passed!\n");
    return 0;
}
