<#
.SYNOPSIS
  Benchmark A/B autonomo em combate 3D pesado (a3perf_heavy.Altis, briefing=0):
  Rodada A = Vanilla (sem DLL) por MeasureSec segundos.
  Rodada B = Build (com DLL injetada via launcher --inject) por MeasureSec segundos.
  Extrai FPS e tempos reais por frame do RPT, CPU por thread e telemetria da DLL.
  Salva o relatorio em texto e o par Baseline/Candidate em JSON.
#>
param(
    [string]$Build = "v0.9.12",
    [ValidateRange(0, 2147483647)][int]$WarmupSec = 25,
    [ValidateRange(1, 2147483647)][int]$MeasureSec = 60,
    [int]$BootTimeoutSec = 300,
    [string]$Arma3Dir = "D:\STEAM\steamapps\common\Arma 3",
    [string]$RepoRoot = "d:\PROJETOS\ARMA3PERFORMANCE"
)
$ErrorActionPreference = "Continue"
. "$PSScriptRoot/autotest_heavy_metrics.ps1"
. "$PSScriptRoot/autotest_heavy_collection.ps1"
$exe      = Join-Path $Arma3Dir "arma3_x64.exe"
$launcher = Join-Path $RepoRoot "builds\$Build\a3perf_launcher.exe"
$dll      = Join-Path $RepoRoot "builds\$Build\@a3perf\intercept\a3perf_x64.dll"
$logDir   = Join-Path $RepoRoot "builds\$Build\@a3perf\intercept\logs"
$resDir   = Join-Path $RepoRoot "builds\$Build\autotest"
New-Item -ItemType Directory -Force $logDir,$resDir -ErrorAction Stop | Out-Null
$reportPath = Join-Path $resDir "ab_heavy_$(Get-Date -f yyyyMMdd_HHmmss_fff).txt"
$pairPath = [IO.Path]::ChangeExtension($reportPath, '.json')

function Run-One([string]$Label, [bool]$Inject) {
    if (Get-Process -Name arma3_x64 -EA SilentlyContinue) { throw "arma3_x64 ja rodando" }
    $argStr = "-noLauncher -useBE=0 -noPause -skipIntro -noSplash -window -xres=960 -yres=540 -enableHT -cpuCount=12 -exThreads=7 -hugePages -filePatching " + '-init=playMission[\"\",\"a3perf_heavy.Altis\"]'
    $before = @(Get-ChildItem $logDir -Filter "a3perf_*.log" -EA SilentlyContinue | % Name)
    $rptDir = Join-Path $env:LOCALAPPDATA "Arma 3"
    $beforeRpt = @(Get-ChildItem $rptDir -Filter "Arma3_x64_*.rpt" -EA SilentlyContinue | % Name)
    $rptStarted = Get-Date
    $p = Start-Process -FilePath $exe -ArgumentList $argStr -WorkingDirectory $Arma3Dir -PassThru -ErrorAction Stop
    Write-Host "[$Label] PID $($p.Id) lancado"
    $live = $false; $dl = (Get-Date).AddSeconds($BootTimeoutSec)
    while ((Get-Date) -lt $dl) {
        if ($p.HasExited) { throw "[$Label] morreu no boot (exit=$($p.ExitCode))" }
        $r = Get-ChildItem $rptDir -File -Filter "Arma3_x64_*.rpt" -EA SilentlyContinue |
            Where-Object { $beforeRpt -notcontains $_.Name } |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if ($r -and (Select-String -Path $r.FullName -Pattern "A3PERF_HEAVY_LIVE:" -Quiet -EA SilentlyContinue)) { $live = $true; break }
        Start-Sleep 4
    }
    if (-not $live) { Stop-Process -Id $p.Id -Force; throw "[$Label] timeout aguardando A3PERF_HEAVY_LIVE" }
    Write-Host "[$Label] Combate 3D ativo!"
    if ($Inject) {
        Start-Sleep 4
        $inj = Start-Process -FilePath $launcher -ArgumentList "--inject $($p.Id) `"$dll`"" -Wait -PassThru
        Write-Host "[$Label] inject exit=$($inj.ExitCode)"
        if ($inj.ExitCode -ne 0) { Stop-Process -Id $p.Id -Force; throw "[$Label] injecao falhou" }
    }
    Start-Sleep $WarmupSec
    $rpt = $r
    $rpt.Refresh()
    $startOffset = $rpt.Length
    $threadCpu = $null; $threadCpuStart = $null; $threadCpuError = $null
    try {
        $threadCpuStart = Get-HeavyThreadCpuSnapshot -Process $p
    } catch {
        $threadCpuError = $_.Exception.Message
    }
    $p.Refresh()
    $c0 = $p.TotalProcessorTime.TotalMilliseconds
    $windowStart = Get-Date
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $durationMs = $MeasureSec * 1000.0
    $early = $false
    while ($clock.Elapsed.TotalMilliseconds -lt $durationMs) {
        if ($p.HasExited) { $early = $true; break }
        $remainingMs = [math]::Ceiling($durationMs - $clock.Elapsed.TotalMilliseconds)
        if ($remainingMs -gt 0) { Start-Sleep -Milliseconds ([int][math]::Min(4000, $remainingMs)) }
    }
    $windowEnd = Get-Date
    $early = $early -or $p.HasExited
    $rpt.Refresh()
    $endOffset = $rpt.Length
    $cpuPct = 0
    if (-not $early) {
        $p.Refresh(); $wall = $clock.Elapsed.TotalMilliseconds
        $cpuPct = [math]::Round((($p.TotalProcessorTime.TotalMilliseconds - $c0) / $wall) * 100 / 12, 1)
        if ($threadCpuStart) {
            try {
                $threadCpuEnd = Get-HeavyThreadCpuSnapshot -Process $p
                $threadCpu = Get-HeavyThreadCpuUsage -Start $threadCpuStart -End $threadCpuEnd
            } catch {
                $threadCpuError = $_.Exception.Message
            }
        }
    }
    if (-not $p.HasExited) { $null = $p.CloseMainWindow(); if (-not $p.WaitForExit(20000)) { Stop-Process -Id $p.Id -Force; $null = $p.WaitForExit(10000) } }
    Start-Sleep 3
    $metrics = $null; $frameMetrics = $null; $dllMetrics = $null; $dllLog = $null; $telemetryErrors = @(); $fault = $false
    try {
        $metrics = Read-HeavyTimedRptWindow -Path $rpt.FullName -RptStarted $rptStarted -WindowStart $windowStart -WindowEnd $windowEnd
        $fault = Select-String -LiteralPath $rpt.FullName -Pattern "Exception code|Fault time" -Quiet -ErrorAction Stop
    } catch {
        $telemetryErrors += $_.Exception.Message
    }
    try {
        $frameMetrics = Read-HeavyFrameWindow -Path $rpt.FullName -WindowStart $windowStart -WindowEnd $windowEnd
    } catch {
        $telemetryErrors += $_.Exception.Message
    }
    if ($Inject) {
        $dllLog = Get-ChildItem $logDir -File -Filter "a3perf_$($p.Id).log" -EA SilentlyContinue |
            Where-Object { $before -notcontains $_.Name } | Select-Object -First 1
        if ($dllLog) {
            try {
                $dllMetrics = Read-HeavyDllTelemetry -Path $dllLog.FullName
            } catch {
                $telemetryErrors += $_.Exception.Message
            }
        }
    }
    return [pscustomobject]@{
        Label=$Label; AvgFps=$metrics.AvgFps; AvgMinFps=$metrics.AvgMinFps; Ticks=$metrics.Ticks; CpuPct=$cpuPct;
        P95Ms=$frameMetrics.P95Ms; CoverageRatio=[double]$frameMetrics.CoverageRatio; FrameSamples=[int]$frameMetrics.FrameSamples;
        ThreadCpu=$threadCpu; ThreadCpuError=$threadCpuError;
        Crash=$fault; Early=$early; Err=$dllMetrics.Errors; Wrn=$dllMetrics.Warnings;
        Rpt=$rpt.FullName; StartOffset=$startOffset; EndOffset=$endOffset; DllLog=$dllLog.FullName;
        RptStarted=$rptStarted; WindowStart=$windowStart; WindowEnd=$windowEnd;
        FirstMissionSecond=$metrics.FirstMissionSecond; LastMissionSecond=$metrics.LastMissionSecond;
        UnitsObserved=$metrics.UnitsObserved;
        TelemetryError=$telemetryErrors -join ' | ';
        CoreReady=$dllMetrics.CoreReady; RuntimeSamples=$dllMetrics.RuntimeSamples;
        MaxUnitMs=$dllMetrics.MaxUnitMs; MaxUnitWindows=$dllMetrics.MaxUnitWindows; NativeFaultLines=$dllMetrics.NativeFaultLines;
        VisLines=$dllMetrics.VisLines; FbLines=$dllMetrics.FbLines; HookLines=$dllMetrics.HookLines
    }
}

$label = 'A_VANILLA'
try {
    $A = Run-One $label $false
    Start-Sleep 4
    $label = "B_$Build"
    $B = Run-One $label $true
} catch {
    Write-HeavyAbRunFailure -Path $reportPath -Label $label -Reason $_.Exception.Message -OccurredAt (Get-Date)
    Write-Host "FAIL ($reportPath)" -ForegroundColor Red
    exit 2
}

[pscustomobject]@{ Baseline = $A; Candidate = $B } |
    ConvertTo-Json -Depth 8 |
    Set-Content -LiteralPath $pairPath -Encoding UTF8 -ErrorAction Stop

$minimumTicks = if ($MeasureSec -ge 60) { 2 } else { 1 }
$failures = @(Get-HeavyAbFailures -Baseline $A -Candidate $B -MinimumTicks $minimumTicks)
$delta = if ($failures.Count -eq 0) {
    $fps = [math]::Round($B.AvgFps - $A.AvgFps, 2)
    $pct = [math]::Round(($fps / $A.AvgFps) * 100, 1)
    "$fps FPS ($pct%)"
} else { 'indisponivel' }
$maxUnit = if ($null -ne $B.MaxUnitMs) { "$($B.MaxUnitMs) ms ($($B.MaxUnitWindows) janelas)" } else { 'indisponivel' }
$out = @()
$out += "=== BENCHMARK A/B COMBATE 3D PESADO (a3perf_heavy.Altis) ==="
$out += "A (Vanilla): avg_diag_fps=$($A.AvgFps)  avg_fpsMin=$($A.AvgMinFps)  ticks=$($A.Ticks)  CPU12T=$($A.CpuPct)%  crash=$($A.Crash)"
$out += "B ($Build) : avg_diag_fps=$($B.AvgFps)  avg_fpsMin=$($B.AvgMinFps)  ticks=$($B.Ticks)  CPU12T=$($B.CpuPct)%  crash=$($B.Crash)  ERR=$($B.Err) WRN=$($B.Wrn)"
$out += "DELTA      : $delta"
$out += "Par JSON   : $pairPath"
foreach ($run in @($A, $B)) {
    $units = if ($run.UnitsObserved.Count) { $run.UnitsObserved -join ', ' } else { 'indisponivel' }
    $missionTime = if ($run.Ticks) { "$($run.FirstMissionSecond)..$($run.LastMissionSecond) s" } else { 'indisponivel' }
    $out += "RPT $($run.Label): $($run.Rpt) inicio=$($run.RptStarted.ToString('o')) bytes=$($run.StartOffset)..$($run.EndOffset)"
    $out += "Janela: $($run.WindowStart.ToString('o')) .. $($run.WindowEnd.ToString('o')) | tempo da missao: $missionTime | unidades observadas: $units"
    $p95 = if ($run.FrameSamples) { "$($run.P95Ms) ms" } else { 'indisponivel' }
    $out += "Frames: p95=$p95 | cobertura=$([math]::Round(100 * $run.CoverageRatio, 2))% | amostras=$($run.FrameSamples)"
    if ($run.ThreadCpu) {
        $threads = $run.ThreadCpu
        $out += "CPU por thread: $($threads.Threads.Count) comparaveis | inicio=$($threads.StartThreads) fim=$($threads.EndThreads) | inacessiveis=$($threads.StartUnreadable)/$($threads.EndUnreadable)"
        foreach ($thread in $threads.Threads) {
            $out += "  TID $($thread.ThreadId): $($thread.CpuPct)% de uma CPU logica | CPU=$($thread.CpuMs) ms"
        }
    } elseif ($run.ThreadCpuError) {
        $out += "CPU por thread indisponivel: $($run.ThreadCpuError)"
    }
}
$out += "log B: $($B.DllLog)"
$out += "max_u B (log completo): $maxUnit"
foreach ($failure in $failures) { $out += "FAIL: $failure" }
$out += "--- VisParChunk:"; $out += $B.VisLines
$out += "--- FrameBudget (ultimas 6):"; $out += $B.FbLines
$out += "--- Hooks:"; $out += $B.HookLines
$out | Tee-Object -FilePath $reportPath -ErrorAction Stop
if ($failures.Count) { Write-Host "FAIL" -ForegroundColor Red; exit 2 }
Write-Host "PASS" -ForegroundColor Green; exit 0
