#include "a3perf/hc_balancer.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace a3perf {

float HcBalancer::compute_group_weight(const AiGroupInfo& g) noexcept {
    if (g.unit_count == 0) return 0.0f;
    float w = static_cast<float>(g.unit_count);
    if (g.in_combat) {
        w *= 1.5f;
    }
    // Groups closer to players run heavier LOS/pathing
    if (g.nearest_player_dist_m < 400.0f) {
        w *= 1.25f;
    } else if (g.nearest_player_dist_m < 900.0f) {
        w *= 1.10f;
    }
    return w;
}

std::vector<GroupTransferDecision> HcBalancer::compute_transfers(
    const std::vector<HcNodeState>& hcs,
    const std::vector<AiGroupInfo>& groups,
    const HcBalanceParams& params) {

    std::vector<GroupTransferDecision> decisions;

    // Collect alive HCs
    struct ActiveHc {
        int32_t owner_id = -1;
        float fps = 50.0f;
        float raw_weight = 0.0f;
        float effective_load() const noexcept {
            // Lower FPS amplifies effective load so struggling HCs receive fewer groups
            const float fps_factor = std::clamp(fps / 45.0f, 0.30f, 1.0f);
            return raw_weight / fps_factor;
        }
    };

    std::vector<ActiveHc> active;
    std::unordered_map<int32_t, size_t> owner_to_idx;
    for (const auto& hc : hcs) {
        if (hc.alive && hc.owner_id > 2) {
            owner_to_idx[hc.owner_id] = active.size();
            active.push_back({hc.owner_id, hc.fps > 1.0f ? hc.fps : 50.0f, 0.0f});
        }
    }
    if (active.empty()) {
        return decisions;
    }

    // Partition eligible groups into unassigned (owned by server/non-HC) vs already on an HC
    struct GroupRef {
        const AiGroupInfo* info = nullptr;
        float weight = 0.0f;
        size_t hc_idx = static_cast<size_t>(-1);
    };

    std::vector<GroupRef> unassigned;
    std::vector<GroupRef> assigned;

    for (const auto& g : groups) {
        if (g.has_player || g.pinned_to_server || g.unit_count == 0) {
            continue;
        }
        const float w = compute_group_weight(g);
        const auto it = owner_to_idx.find(g.current_owner_id);
        if (it == owner_to_idx.end()) {
            unassigned.push_back({&g, w, static_cast<size_t>(-1)});
        } else {
            active[it->second].raw_weight += w;
            assigned.push_back({&g, w, it->second});
        }
    }

    // Stage 1: Initial offload of server-owned AI groups using Longest Processing Time first (LPT)
    std::sort(unassigned.begin(), unassigned.end(), [](const GroupRef& a, const GroupRef& b) {
        return a.weight > b.weight;
    });

    for (const auto& gr : unassigned) {
        if (decisions.size() >= params.max_transfers_per_cycle) {
            return decisions;
        }
        if ((params.now_sec - gr.info->last_transfer_time_sec) < params.transfer_cooldown_sec) {
            continue;
        }
        size_t best_idx = 0;
        float best_load = active[0].effective_load();
        for (size_t i = 1; i < active.size(); ++i) {
            const float ld = active[i].effective_load();
            if (ld < best_load) {
                best_load = ld;
                best_idx = i;
            }
        }
        decisions.push_back({gr.info->group_id, gr.info->current_owner_id, active[best_idx].owner_id});
        active[best_idx].raw_weight += gr.weight;
    }

    // Stage 2: Continuous rebalancing across active HCs if >= 2 HCs exist
    if (active.size() < 2) {
        return decisions;
    }

    while (decisions.size() < params.max_transfers_per_cycle) {
        size_t max_idx = 0;
        size_t min_idx = 0;
        for (size_t i = 1; i < active.size(); ++i) {
            if (active[i].effective_load() > active[max_idx].effective_load()) max_idx = i;
            if (active[i].effective_load() < active[min_idx].effective_load()) min_idx = i;
        }
        if (max_idx == min_idx) break;

        const float max_load = active[max_idx].effective_load();
        const float min_load = active[min_idx].effective_load();
        if (max_load <= 0.01f) break;

        const float imbalance = (max_load - min_load) / max_load;
        const bool fps_stressed = active[max_idx].fps < params.min_fps_threshold;

        if (!fps_stressed && imbalance <= params.max_load_imbalance) {
            break;
        }

        // Find best candidate group on max_idx that strictly reduces imbalance without flipping it
        size_t best_cand = static_cast<size_t>(-1);
        float best_score = -1.0f;
        const float current_gap = max_load - min_load;

        for (size_t gi = 0; gi < assigned.size(); ++gi) {
            const auto& gr = assigned[gi];
            if (gr.hc_idx != max_idx) continue;
            if ((params.now_sec - gr.info->last_transfer_time_sec) < params.transfer_cooldown_sec) continue;

            // Simulate moving gr from max_idx to min_idx
            const float src_fps_f = std::clamp(active[max_idx].fps / 45.0f, 0.30f, 1.0f);
            const float dst_fps_f = std::clamp(active[min_idx].fps / 45.0f, 0.30f, 1.0f);
            const float new_max = (active[max_idx].raw_weight - gr.weight) / src_fps_f;
            const float new_min = (active[min_idx].raw_weight + gr.weight) / dst_fps_f;
            const float new_gap = std::fabs(new_max - new_min);

            if (new_gap < current_gap * 0.95f) {
                // Prefer non-combat groups to minimize AI state hiccups
                const float combat_penalty = gr.info->in_combat ? 0.5f : 1.0f;
                const float improvement = (current_gap - new_gap) * combat_penalty;
                if (improvement > best_score) {
                    best_score = improvement;
                    best_cand = gi;
                }
            }
        }

        if (best_cand == static_cast<size_t>(-1)) {
            break;
        }

        auto& chosen = assigned[best_cand];
        decisions.push_back({chosen.info->group_id, active[max_idx].owner_id, active[min_idx].owner_id});
        active[max_idx].raw_weight -= chosen.weight;
        active[min_idx].raw_weight += chosen.weight;
        chosen.hc_idx = min_idx;
    }

    return decisions;
}

} // namespace a3perf
