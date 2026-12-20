#include "a3perf/cpu_topology.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

namespace a3perf {

uint32_t popcount64(uint64_t mask) noexcept {
    uint32_t c = 0;
    while (mask != 0) {
        mask &= (mask - 1ULL);
        ++c;
    }
    return c;
}

uint32_t first_set_bit64(uint64_t mask) noexcept {
    if (mask == 0) return 0;
    uint32_t idx = 0;
    while ((mask & 1ULL) == 0) {
        mask >>= 1ULL;
        ++idx;
    }
    return idx;
}

uint32_t last_set_bit64(uint64_t mask) noexcept {
    if (mask == 0) return 0;
    uint32_t idx = 0;
    uint32_t last = 0;
    while (mask != 0) {
        if (mask & 1ULL) last = idx;
        mask >>= 1ULL;
        ++idx;
    }
    return last;
}

namespace {

uint64_t range_mask_local(uint32_t first_bit, uint32_t count) noexcept {
    if (count == 0 || first_bit >= 64) return 0;
    const uint32_t clamped = std::min(count, 64u - first_bit);
    if (clamped == 64) return ~0ULL;
    return ((1ULL << clamped) - 1ULL) << first_bit;
}

// Takes up to `count` set bits from `mask`, starting from the lowest or highest bit.
uint64_t take_bits_low(uint64_t mask, uint32_t count) noexcept {
    uint64_t out = 0;
    uint32_t taken = 0;
    for (uint32_t b = 0; b < 64 && taken < count; ++b) {
        if (mask & (1ULL << b)) {
            out |= (1ULL << b);
            ++taken;
        }
    }
    return out;
}

uint64_t take_bits_high(uint64_t mask, uint32_t count) noexcept {
    uint64_t out = 0;
    uint32_t taken = 0;
    for (int b = 63; b >= 0 && taken < count; --b) {
        const uint64_t bit = 1ULL << static_cast<uint32_t>(b);
        if (mask & bit) {
            out |= bit;
            ++taken;
        }
    }
    return out;
}

std::string format_mask_range(uint64_t mask) {
    if (mask == 0) return "Livre";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "T%u-T%u", first_set_bit64(mask), last_set_bit64(mask));
    return buf;
}

// Partitions `secondary_mask` across LocalServer + up to 4 HCs cleanly.
void partition_secondary_workers(uint64_t secondary_mask, UniversalAffinityPlan& plan) {
    plan.secondary_mask = secondary_mask;
    const uint32_t sec_bits = popcount64(secondary_mask);
    if (sec_bits == 0) {
        plan.server_mask = 0;
        for (auto& m : plan.hc_masks) m = 0;
        return;
    }

    if (sec_bits >= 6) {
        // Reserve ~1/3 (min 2 threads) for server, split rest across HC1 & HC2
        const uint32_t srv_bits = std::max(2u, sec_bits / 3u);
        plan.server_mask = take_bits_low(secondary_mask, srv_bits);
        const uint64_t hc_pool = secondary_mask & ~plan.server_mask;
        const uint32_t hc_pool_bits = popcount64(hc_pool);
        const uint32_t half_hc = std::max(1u, hc_pool_bits / 2u);
        plan.hc_masks[0] = take_bits_low(hc_pool, half_hc);
        plan.hc_masks[1] = (hc_pool & ~plan.hc_masks[0]) ? (hc_pool & ~plan.hc_masks[0]) : hc_pool;
        plan.hc_masks[2] = hc_pool;
        plan.hc_masks[3] = hc_pool;
    } else if (sec_bits >= 4) {
        plan.server_mask = take_bits_low(secondary_mask, 2u);
        const uint64_t hc_pool = secondary_mask & ~plan.server_mask;
        plan.hc_masks[0] = hc_pool;
        plan.hc_masks[1] = hc_pool;
        plan.hc_masks[2] = secondary_mask;
        plan.hc_masks[3] = secondary_mask;
    } else if (sec_bits >= 2) {
        plan.server_mask = take_bits_low(secondary_mask, 1u);
        const uint64_t hc_pool = secondary_mask & ~plan.server_mask;
        plan.hc_masks[0] = hc_pool ? hc_pool : secondary_mask;
        plan.hc_masks[1] = secondary_mask;
        plan.hc_masks[2] = secondary_mask;
        plan.hc_masks[3] = secondary_mask;
    } else {
        plan.server_mask = secondary_mask;
        for (auto& m : plan.hc_masks) m = secondary_mask;
    }
}

bool read_reg_string(HKEY root, const wchar_t* subkey, const wchar_t* value_name, std::wstring& out) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD bytes = 0;
    bool ok = false;
    if (RegQueryValueExW(hKey, value_name, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && bytes >= sizeof(wchar_t)) {
        std::wstring buf(bytes / sizeof(wchar_t), L'\0');
        if (RegQueryValueExW(hKey, value_name, nullptr, &type,
                             reinterpret_cast<LPBYTE>(buf.data()), &bytes) == ERROR_SUCCESS) {
            while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
            out = std::move(buf);
            ok = !out.empty();
        }
    }
    RegCloseKey(hKey);
    return ok;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace

CpuTopology make_synthetic_topology(uint32_t logical_cpus) {
    CpuTopology topo{};
    topo.logical_cpus = std::clamp(logical_cpus, 1u, 64u);
    topo.system_mask = range_mask_local(0, topo.logical_cpus);
    topo.has_smt = (topo.logical_cpus >= 8 && (topo.logical_cpus % 2u) == 0u);
    topo.physical_cores = topo.has_smt ? (topo.logical_cpus / 2u) : topo.logical_cpus;

    if (topo.has_smt) {
        for (uint32_t i = 0; i < topo.logical_cpus; i += 2u) {
            topo.core_masks.push_back(range_mask_local(i, 2u));
        }
    } else {
        for (uint32_t i = 0; i < topo.logical_cpus; ++i) {
            topo.core_masks.push_back(1ULL << i);
        }
    }

    // Legacy 12T layout (e.g. Ryzen 5 4600G 6+6) when queried without real OS cache info
    if (topo.logical_cpus == 12u) {
        topo.kind = CpuTopologyKind::MultiCcxOrCcd;
        topo.l3_domains.push_back({range_mask_local(0, 6), 4096});
        topo.l3_domains.push_back({range_mask_local(6, 6), 4096});
    } else {
        topo.kind = CpuTopologyKind::SingleDomain;
        topo.l3_domains.push_back({topo.system_mask, 0});
    }
    return topo;
}

CpuTopology detect_host_cpu_topology() {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uint32_t fallback_cpus = std::clamp<uint32_t>(
        (si.dwNumberOfProcessors > 0) ? si.dwNumberOfProcessors : 4u, 1u, 64u);

    DWORD_PTR proc_mask = 0, sys_mask = 0;
    uint64_t active_sys_mask = range_mask_local(0, fallback_cpus);
    if (GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) && sys_mask != 0) {
        active_sys_mask = static_cast<uint64_t>(sys_mask);
    }

    CpuTopology topo{};
    topo.system_mask = active_sys_mask;
    topo.logical_cpus = popcount64(active_sys_mask);
    if (topo.logical_cpus == 0) {
        return make_synthetic_topology(fallback_cpus);
    }

    // 1. Query physical cores & EfficiencyClass (Intel Hybrid P/E cores)
    {
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
        if (len > 0) {
            std::vector<uint8_t> buf(len);
            if (GetLogicalProcessorInformationEx(
                    RelationProcessorCore,
                    reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()),
                    &len)) {
                struct CoreInfo {
                    uint64_t mask = 0;
                    uint8_t eff_class = 0;
                };
                std::vector<CoreInfo> cores;
                uint8_t max_eff = 0;
                uint8_t min_eff = 255;

                size_t offset = 0;
                while (offset + 8u <= len) {
                    const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + offset);
                    if (info->Size < 8u || offset + info->Size > len) break;
                    if (info->Relationship == RelationProcessorCore && info->Processor.GroupCount > 0) {
                        // Group 0 only (first 64 logical processors)
                        if (info->Processor.GroupMask[0].Group == 0) {
                            const uint64_t m = static_cast<uint64_t>(info->Processor.GroupMask[0].Mask) & active_sys_mask;
                            if (m != 0) {
                                const uint8_t eff = info->Processor.EfficiencyClass;
                                cores.push_back({m, eff});
                                max_eff = std::max(max_eff, eff);
                                min_eff = std::min(min_eff, eff);
                                if (popcount64(m) > 1u) {
                                    topo.has_smt = true;
                                }
                            }
                        }
                    }
                    offset += info->Size;
                }

                std::sort(cores.begin(), cores.end(), [](const CoreInfo& a, const CoreInfo& b) {
                    return first_set_bit64(a.mask) < first_set_bit64(b.mask);
                });

                topo.physical_cores = static_cast<uint32_t>(cores.size());
                for (const auto& c : cores) {
                    topo.core_masks.push_back(c.mask);
                }
                if (max_eff > min_eff) {
                    for (const auto& c : cores) {
                        if (c.eff_class == max_eff) {
                            topo.p_core_mask |= c.mask;
                        } else {
                            topo.e_core_mask |= c.mask;
                        }
                    }
                }
            }
        }
    }

    // 2. Query L3 Cache domains (CCX / CCD boundaries)
    {
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
        if (len > 0) {
            std::vector<uint8_t> buf(len);
            if (GetLogicalProcessorInformationEx(
                    RelationCache,
                    reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()),
                    &len)) {
                std::set<uint64_t> seen_masks;
                size_t offset = 0;
                while (offset + 8u <= len) {
                    const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + offset);
                    if (info->Size < 8u || offset + info->Size > len) break;
                    if (info->Relationship == RelationCache && info->Cache.Level == 3) {
                        if (info->Cache.GroupMask.Group == 0) {
                            const uint64_t m = static_cast<uint64_t>(info->Cache.GroupMask.Mask) & active_sys_mask;
                            if (m != 0 && seen_masks.insert(m).second) {
                                topo.l3_domains.push_back({m, info->Cache.CacheSize / 1024u});
                            }
                        }
                    }
                    offset += info->Size;
                }
                std::sort(topo.l3_domains.begin(), topo.l3_domains.end(),
                          [](const L3CacheDomain& a, const L3CacheDomain& b) {
                              return first_set_bit64(a.mask) < first_set_bit64(b.mask);
                          });
            }
        }
    }

    if (topo.physical_cores == 0) {
        topo.physical_cores = topo.logical_cpus;
        for (uint32_t b = 0; b < 64; ++b) {
            if (active_sys_mask & (1ULL << b)) {
                topo.core_masks.push_back(1ULL << b);
            }
        }
    }

    // Classify topology kind
    if (topo.p_core_mask != 0 && topo.e_core_mask != 0) {
        topo.kind = CpuTopologyKind::HybridPE;
    } else if (topo.l3_domains.size() >= 2u) {
        // Count L3 domains with at least 4 logical threads
        uint32_t meaningful_domains = 0;
        for (const auto& d : topo.l3_domains) {
            if (popcount64(d.mask) >= 4u) ++meaningful_domains;
        }
        topo.kind = (meaningful_domains >= 2u) ? CpuTopologyKind::MultiCcxOrCcd : CpuTopologyKind::SingleDomain;
    } else {
        topo.kind = CpuTopologyKind::SingleDomain;
    }

    return topo;
}

UniversalAffinityPlan compute_universal_affinity_plan(const CpuTopology& topo) {
    UniversalAffinityPlan plan{};
    plan.kind = topo.kind;
    const uint64_t sys_mask = (topo.system_mask != 0)
        ? topo.system_mask
        : range_mask_local(0, std::clamp(topo.logical_cpus, 1u, 64u));
    const uint32_t logical = popcount64(sys_mask);
    const uint32_t phys = (topo.physical_cores > 0) ? topo.physical_cores : logical;

    // Small CPU fallback (<= 4 logical threads): do not hard-pin to avoid OS starvation
    if (logical <= 4u) {
        plan.isolation_supported = false;
        plan.client_primary_mask = 0ULL;
        plan.secondary_mask = 0ULL;
        plan.server_mask = 0ULL;
        plan.client_cpu_count_isolated = std::clamp(logical, 2u, 4u);
        plan.client_cpu_count_free = std::clamp(logical, 2u, 4u);
        plan.secondary_cpu_count = 2u;
        plan.ideal_main_cpu = first_set_bit64(sys_mask);
        plan.primary_label = "CPU Livre";
        plan.secondary_label = "Compartilhado";
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%uC/%uT (Livre - sem isolamento rigido)", phys, logical);
        plan.summary = buf;
        return plan;
    }

    // Case A: Intel Hybrid (P-Cores + E-Cores)
    if (topo.kind == CpuTopologyKind::HybridPE &&
        (topo.p_core_mask & sys_mask) != 0 &&
        (topo.e_core_mask & sys_mask) != 0) {
        const uint64_t p_mask = topo.p_core_mask & sys_mask;
        const uint64_t e_mask = topo.e_core_mask & sys_mask;
        plan.client_primary_mask = p_mask;
        partition_secondary_workers(e_mask, plan);
        plan.isolation_supported = true;
        plan.ideal_main_cpu = first_set_bit64(p_mask);

        const uint32_t p_bits = popcount64(p_mask);
        const uint32_t e_bits = popcount64(e_mask);
        plan.client_cpu_count_isolated = std::clamp((p_bits > 1u) ? (p_bits - 1u) : p_bits, 2u, 8u);
        plan.client_cpu_count_free = std::clamp(p_bits, 2u, 8u);
        plan.secondary_cpu_count = std::clamp(e_bits / 2u, 2u, 4u);
        plan.primary_label = "P-Cores (" + format_mask_range(p_mask) + ")";
        plan.secondary_label = "E-Cores (" + format_mask_range(e_mask) + ")";

        char buf[128];
        std::snprintf(buf, sizeof(buf), "Hybrid P+E %uC/%uT (Host %uT P-Cores | Workers %uT E-Cores)",
                      phys, logical, p_bits, e_bits);
        plan.summary = buf;
        return plan;
    }

    // Case B: AMD Multi-CCX / Multi-CCD (2+ L3 domains, e.g., 4600G, 3600, 5900X, 7950X3D)
    if (topo.kind == CpuTopologyKind::MultiCcxOrCcd && topo.l3_domains.size() >= 2u) {
        // Prefer the L3 domain with the largest cache (e.g., 3D V-Cache CCD0 on 7950X3D/7900X3D),
        // breaking ties by lowest logical CPU index.
        size_t best_idx = 0;
        for (size_t i = 1; i < topo.l3_domains.size(); ++i) {
            const uint64_t m_i = topo.l3_domains[i].mask & sys_mask;
            const uint64_t m_b = topo.l3_domains[best_idx].mask & sys_mask;
            if (popcount64(m_i) >= 4u &&
                topo.l3_domains[i].cache_size_kb > topo.l3_domains[best_idx].cache_size_kb) {
                best_idx = i;
            } else if (popcount64(m_b) < 4u && popcount64(m_i) >= 4u) {
                best_idx = i;
            }
        }

        const uint64_t primary = topo.l3_domains[best_idx].mask & sys_mask;
        const uint64_t secondary = sys_mask & ~primary;
        if (primary != 0 && secondary != 0) {
            plan.client_primary_mask = primary;
            partition_secondary_workers(secondary, plan);
            plan.isolation_supported = true;
            plan.ideal_main_cpu = first_set_bit64(primary);

            const uint32_t pri_bits = popcount64(primary);
            const uint32_t sec_bits = popcount64(secondary);
            plan.client_cpu_count_isolated = std::clamp((pri_bits > 1u) ? (pri_bits - 1u) : pri_bits, 2u, 8u);
            plan.client_cpu_count_free = std::clamp(logical, 2u, 8u);
            plan.secondary_cpu_count = std::clamp(sec_bits >= 8u ? 4u : 2u, 2u, 4u);
            plan.primary_label = "CCX/CCD0 (" + format_mask_range(primary) + ")";
            plan.secondary_label = "CCX/CCD1 (" + format_mask_range(secondary) + ")";

            char buf[128];
            std::snprintf(buf, sizeof(buf), "%zu-CCX/CCD %uC/%uT (Host %uT | Workers %uT)",
                          topo.l3_domains.size(), phys, logical, pri_bits, sec_bits);
            plan.summary = buf;
            return plan;
        }
    }

    // Case C: Single-CCX / Monolithic CPU (>= 6 logical threads: e.g., 5800X3D 8C/16T, 5600X 6C/12T, i5-9400F 6C/6T)
    // Partition by whole physical cores so Host and Workers never share an SMT sibling!
    uint64_t primary = 0;
    uint64_t secondary = 0;
    if (topo.core_masks.size() >= 4u) {
        // Reserve ~25%..33% of physical cores (minimum 2 cores) for Dedicated/HC workers;
        // on 8C/16T (5800X3D): 6 cores (12T) Host + 2 cores (4T) Workers -> 100% of 16T used!
        // on 6C/12T (5600X):   4 cores (8T)  Host + 2 cores (4T) Workers -> 100% of 12T used!
        // on 6C/6T  (i5-9400F):4 cores (4T)  Host + 2 cores (2T) Workers -> 100% of 6T used!
        // on 4C/8T  (i7-7700K):2 cores (4T)  Host + 2 cores (4T) Workers -> 100% of 8T used!
        const size_t total_cores = topo.core_masks.size();
        const size_t worker_cores = std::clamp<size_t>(total_cores / 4u, 2u, std::max<size_t>(2u, total_cores / 2u));
        const size_t host_cores = total_cores - worker_cores;
        for (size_t i = 0; i < total_cores; ++i) {
            if (i < host_cores) {
                primary |= (topo.core_masks[i] & sys_mask);
            } else {
                secondary |= (topo.core_masks[i] & sys_mask);
            }
        }
    } else {
        const uint32_t sec_bits = std::max(2u, logical / 3u);
        secondary = take_bits_high(sys_mask, sec_bits);
        primary = sys_mask & ~secondary;
    }

    plan.client_primary_mask = primary;
    partition_secondary_workers(secondary, plan);
    plan.isolation_supported = (primary != 0 && secondary != 0);
    plan.ideal_main_cpu = first_set_bit64(primary != 0 ? primary : sys_mask);

    const uint32_t pri_bits = popcount64(primary);
    const uint32_t sec_bits = popcount64(secondary);
    plan.client_cpu_count_isolated = std::clamp((pri_bits > 1u) ? (pri_bits - 1u) : pri_bits, 2u, 8u);
    plan.client_cpu_count_free = std::clamp(logical, 2u, 8u);
    plan.secondary_cpu_count = std::clamp(sec_bits >= 6u ? 4u : 2u, 2u, 4u);
    plan.primary_label = "Host (" + format_mask_range(primary) + ")";
    plan.secondary_label = "Workers (" + format_mask_range(secondary) + ")";

    char buf[128];
    std::snprintf(buf, sizeof(buf), "1-CCX %uC/%uT (Host %uT | Workers %uT)",
                  phys, logical, pri_bits, sec_bits);
    plan.summary = buf;
    return plan;
}

std::string detect_arma3_install_dir() {
    auto is_valid_a3 = [](const std::filesystem::path& p) -> bool {
        std::error_code ec;
        return !p.empty() && std::filesystem::exists(p / "arma3_x64.exe", ec);
    };

    // 1. Bohemia Interactive registry keys
    std::wstring reg_val;
    if (read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Bohemia Interactive\\arma 3", L"main", reg_val) ||
        read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Bohemia Interactive\\arma 3", L"main", reg_val)) {
        const std::filesystem::path p(reg_val);
        if (is_valid_a3(p)) return wide_to_utf8(p.wstring());
    }

    // 2. Steam install path + libraryfolders.vdf
    if (read_reg_string(HKEY_CURRENT_USER, L"SOFTWARE\\Valve\\Steam", L"SteamPath", reg_val) ||
        read_reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath", reg_val)) {
        const std::filesystem::path steam_root(reg_val);
        const auto direct = steam_root / "steamapps" / "common" / "Arma 3";
        if (is_valid_a3(direct)) return wide_to_utf8(direct.wstring());

        const auto vdf_path = steam_root / "steamapps" / "libraryfolders.vdf";
        std::ifstream f(vdf_path);
        if (f.is_open()) {
            std::string line;
            while (std::getline(f, line)) {
                const size_t key_pos = line.find("\"path\"");
                if (key_pos == std::string::npos) continue;
                const size_t q1 = line.find('"', key_pos + 6);
                if (q1 == std::string::npos) continue;
                const size_t q2 = line.find('"', q1 + 1);
                if (q2 == std::string::npos) continue;
                std::string raw = line.substr(q1 + 1, q2 - q1 - 1);
                std::string unescaped;
                unescaped.reserve(raw.size());
                for (size_t i = 0; i < raw.size(); ++i) {
                    if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') {
                        unescaped.push_back('\\');
                        ++i;
                    } else {
                        unescaped.push_back(raw[i]);
                    }
                }
                const auto candidate = std::filesystem::path(unescaped) / "steamapps" / "common" / "Arma 3";
                if (is_valid_a3(candidate)) return wide_to_utf8(candidate.wstring());
            }
        }
    }

    // 3. Common fallback drives
    const char* fallbacks[] = {
        "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Arma 3",
        "D:\\Steam\\steamapps\\common\\Arma 3",
        "D:\\SteamLibrary\\steamapps\\common\\Arma 3",
        "E:\\SteamLibrary\\steamapps\\common\\Arma 3",
    };
    for (const char* fb : fallbacks) {
        const std::filesystem::path p(fb);
        if (is_valid_a3(p)) return fb;
    }
    return {};
}

} // namespace a3perf
