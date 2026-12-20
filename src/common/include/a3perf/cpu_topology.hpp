#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a3perf {

struct L3CacheDomain {
    uint64_t mask = 0;
    uint32_t cache_size_kb = 0;
};

enum class CpuTopologyKind : uint8_t {
    Unknown = 0,
    SingleDomain = 1,
    MultiCcxOrCcd = 2,
    HybridPE = 3,
};

struct CpuTopology {
    uint32_t logical_cpus = 0;
    uint32_t physical_cores = 0;
    bool has_smt = false;
    CpuTopologyKind kind = CpuTopologyKind::Unknown;
    uint64_t system_mask = 0;
    uint64_t p_core_mask = 0;
    uint64_t e_core_mask = 0;
    std::vector<L3CacheDomain> l3_domains;
    std::vector<uint64_t> core_masks;
};

struct UniversalAffinityPlan {
    uint64_t client_primary_mask = 0;
    uint64_t secondary_mask = 0;
    uint64_t server_mask = 0;
    uint64_t hc_masks[4] = {0, 0, 0, 0};
    uint32_t client_cpu_count_isolated = 4;
    uint32_t client_cpu_count_free = 4;
    uint32_t secondary_cpu_count = 2;
    uint32_t ideal_main_cpu = 0;
    bool isolation_supported = false;
    CpuTopologyKind kind = CpuTopologyKind::Unknown;
    std::string primary_label;
    std::string secondary_label;
    std::string summary;
};

// Detects the real host CPU topology (L3 CCX/CCD domains, SMT, Intel Hybrid P/E cores)
// using GetLogicalProcessorInformationEx with safe fallback.
CpuTopology detect_host_cpu_topology();

// Builds a deterministic synthetic topology from logical CPU count (fallback & unit tests).
CpuTopology make_synthetic_topology(uint32_t logical_cpus);

// Computes an optimal, non-overlapping affinity & worker plan for any CPU architecture.
UniversalAffinityPlan compute_universal_affinity_plan(const CpuTopology& topo);

// Helper bit operations for 64-bit affinity masks.
uint32_t popcount64(uint64_t mask) noexcept;
uint32_t first_set_bit64(uint64_t mask) noexcept;
uint32_t last_set_bit64(uint64_t mask) noexcept;

// Attempts to auto-detect the Arma 3 installation folder via Windows Registry / Steam libraries.
// Returns empty string if not found.
std::string detect_arma3_install_dir();

} // namespace a3perf
