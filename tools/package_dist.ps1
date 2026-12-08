param(
    [string]$Version = "v0.5.0"
)
$ErrorActionPreference = "Stop"

$root = "d:\PROJETOS\ARMA3PERFORMANCE"
$build = Join-Path $root "build"
$dist = Join-Path $root ("builds\" + $Version)
$modOut = Join-Path $dist "@a3perf"

Write-Host "=== Packaging A3Perf $Version -> $dist ==="

if (Test-Path $modOut) { Remove-Item -Recurse -Force $modOut }
New-Item -ItemType Directory -Force -Path `
    $modOut,
    (Join-Path $modOut "addons"),
    (Join-Path $modOut "intercept"),
    (Join-Path $modOut "presets"),
    (Join-Path $dist "benchmark\benchmark_200ai.Altis") | Out-Null

# 1. Core mod metadata & binaries
Copy-Item (Join-Path $root "mod\@a3perf\mod.cpp") (Join-Path $modOut "mod.cpp") -Force
Copy-Item (Join-Path $root "third_party\intercept\build\win64\intercept\intercept_x64.dll") (Join-Path $modOut "intercept_x64.dll") -Force
Copy-Item (Join-Path $build "a3perf_x64.dll") (Join-Path $modOut "intercept\a3perf_x64.dll") -Force
Copy-Item (Join-Path $build "a3perf_launcher.exe") (Join-Path $dist "a3perf_launcher.exe") -Force

# 2. Pack PBOs (intercept_core.pbo + a3perf_core.pbo)
$packer = Join-Path $root "tools\pack_pbo.ps1"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File $packer `
    -SourceDir (Join-Path $root "third_party\intercept\addons\core") `
    -OutputPbo (Join-Path $modOut "addons\intercept_core.pbo")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

powershell.exe -NoProfile -ExecutionPolicy Bypass -File $packer `
    -SourceDir (Join-Path $root "mod\@a3perf\addons\a3perf_core") `
    -OutputPbo (Join-Path $modOut "addons\a3perf_core.pbo")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# 3. Export default preset JSON files
$presets = @{
    "max_fps.json" = @{
        preset = 0; enabled = $true; overlay_visible_on_start = $false; pin_client_to_ccx0 = $true
        worker_threads = 0; overlay_hotkey_vk = 120; apply_budget_ms = 0.4
        culling = @{ enabled = $true; min_safe_dist_m = 90; max_dist_m = 1000; hysteresis_frames = 5; ray_step_m = 10 }
        dynsim  = @{ enabled = $true; infantry_dist_m = 700; vehicle_dist_m = 1200; combat_grace_sec = 20 }
        auto_vd = @{ enabled = $true; target_fps = 65; min_view_distance = 650; max_view_distance = 2000; object_distance_ratio = 0.65 }
        hc      = @{ enabled = $true; count = 2; rebalance_interval_sec = 5; max_load_imbalance = 0.2; min_fps_threshold = 25; server_port = 2302 }
        rv4_engine = @{ ccx1_isolate_secondary = $true; engine_culling_enabled = $true; engine_sim_lod_enabled = $true; engine_shadow_cull_enabled = $true; near_full_sim_dist_m = 160; shadow_max_dist_m = 130 }
    }
    "balanced.json" = @{
        preset = 1; enabled = $true; overlay_visible_on_start = $false; pin_client_to_ccx0 = $false
        worker_threads = 0; overlay_hotkey_vk = 120; apply_budget_ms = 0.5
        culling = @{ enabled = $true; min_safe_dist_m = 150; max_dist_m = 1400; hysteresis_frames = 8; ray_step_m = 12 }
        dynsim  = @{ enabled = $true; infantry_dist_m = 950; vehicle_dist_m = 1600; combat_grace_sec = 30 }
        auto_vd = @{ enabled = $true; target_fps = 60; min_view_distance = 800; max_view_distance = 2600; object_distance_ratio = 0.75 }
        hc      = @{ enabled = $true; count = 2; rebalance_interval_sec = 5; max_load_imbalance = 0.2; min_fps_threshold = 25; server_port = 2302 }
        rv4_engine = @{ ccx1_isolate_secondary = $true; engine_culling_enabled = $true; engine_sim_lod_enabled = $true; engine_shadow_cull_enabled = $true; near_full_sim_dist_m = 200; shadow_max_dist_m = 180 }
    }
    "fidelity.json" = @{
        preset = 2; enabled = $true; overlay_visible_on_start = $false; pin_client_to_ccx0 = $false
        worker_threads = 0; overlay_hotkey_vk = 120; apply_budget_ms = 0.6
        culling = @{ enabled = $true; min_safe_dist_m = 250; max_dist_m = 2400; hysteresis_frames = 14; ray_step_m = 15 }
        dynsim  = @{ enabled = $true; infantry_dist_m = 1400; vehicle_dist_m = 2200; combat_grace_sec = 45 }
        auto_vd = @{ enabled = $false; target_fps = 50; min_view_distance = 1400; max_view_distance = 3800; object_distance_ratio = 0.85 }
        hc      = @{ enabled = $true; count = 2; rebalance_interval_sec = 5; max_load_imbalance = 0.2; min_fps_threshold = 25; server_port = 2302 }
        rv4_engine = @{ ccx1_isolate_secondary = $true; engine_culling_enabled = $true; engine_sim_lod_enabled = $true; engine_shadow_cull_enabled = $false; near_full_sim_dist_m = 300; shadow_max_dist_m = 280 }
    }
    "multicore_hc.json" = @{
        preset = 3; enabled = $true; overlay_visible_on_start = $false; pin_client_to_ccx0 = $true
        worker_threads = 0; overlay_hotkey_vk = 120; apply_budget_ms = 0.5
        culling = @{ enabled = $true; min_safe_dist_m = 150; max_dist_m = 1600; hysteresis_frames = 8; ray_step_m = 12 }
        dynsim  = @{ enabled = $true; infantry_dist_m = 1100; vehicle_dist_m = 1800; combat_grace_sec = 35 }
        auto_vd = @{ enabled = $true; target_fps = 60; min_view_distance = 900; max_view_distance = 2800; object_distance_ratio = 0.78 }
        hc      = @{ enabled = $true; count = 2; rebalance_interval_sec = 4; max_load_imbalance = 0.15; min_fps_threshold = 28; server_port = 2302 }
        rv4_engine = @{ ccx1_isolate_secondary = $true; engine_culling_enabled = $true; engine_sim_lod_enabled = $true; engine_shadow_cull_enabled = $true; near_full_sim_dist_m = 200; shadow_max_dist_m = 180 }
    }
}

foreach ($kv in $presets.GetEnumerator()) {
    $kv.Value | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 (Join-Path $modOut "presets\$($kv.Key)")
}

# Copy standalone benchmark console script
Copy-Item (Join-Path $root "mod\@a3perf\addons\a3perf_core\fn_runBenchmark.sqf") (Join-Path $dist "benchmark\benchmark_200ai_console.sqf") -Force

Write-Host "=== Packaging complete ==="
Get-ChildItem -Recurse $dist | Select-Object FullName, Length | Format-Table -AutoSize
