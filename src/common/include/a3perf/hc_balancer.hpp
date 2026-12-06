#pragma once

#include <cstdint>
#include <vector>

namespace a3perf {

struct HcNodeState {
    int32_t owner_id = -1;
    float fps = 50.0f;
    bool alive = true;
};

struct AiGroupInfo {
    uint64_t group_id = 0;
    int32_t current_owner_id = 2; // 2 = dedicated server in Arma 3
    uint32_t unit_count = 0;
    float nearest_player_dist_m = 1000.0f;
    bool in_combat = false;
    bool has_player = false;
    bool pinned_to_server = false;
    double last_transfer_time_sec = -1000.0;
};

struct HcBalanceParams {
    float min_fps_threshold = 25.0f;
    float max_load_imbalance = 0.20f;
    double transfer_cooldown_sec = 15.0;
    double now_sec = 0.0;
    uint32_t max_transfers_per_cycle = 8;
};

struct GroupTransferDecision {
    uint64_t group_id = 0;
    int32_t from_owner_id = 2;
    int32_t target_owner_id = -1;
};

class HcBalancer {
public:
    static float compute_group_weight(const AiGroupInfo& g) noexcept;

    // Computes optimal setGroupOwner transfers (both initial offload from server and rebalancing).
    static std::vector<GroupTransferDecision> compute_transfers(
        const std::vector<HcNodeState>& hcs,
        const std::vector<AiGroupInfo>& groups,
        const HcBalanceParams& params);
};

} // namespace a3perf
