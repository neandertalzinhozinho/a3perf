<#
.SYNOPSIS
  Compara a missao instalada com e sem @a3perf carregado como mod local.
  As duas rodadas usam a mesma telemetria SQF, os mesmos mods opcionais e perfis novos.
#>
param(
    [Parameter(Mandatory)][string]$CandidateMod,
    [string]$Arma3Dir = 'D:\STEAM\steamapps\common\Arma 3',
    [string]$TelemetryMod = '',
    [string]$CbaMod = 'D:/Steam/steamapps/workshop/content/107410/450814997',
    [string[]]$AdditionalMods = @(),
    [ValidateSet('Native12T','Quarantine','SafeNative')][string]$SensorMode = 'SafeNative',
    [ValidateSet('Normal','Hidden')][string]$WindowStyle = 'Normal',
    [ValidateRange(0, 600)][int]$WarmupSec = 25,
    [ValidateRange(30, 3600)][int]$MeasureSec = 60,
    [ValidateRange(1, 600)][int]$BootTimeoutSec = 180
)

$ErrorActionPreference = 'Stop'
if (-not $TelemetryMod) { $TelemetryMod = Join-Path $PSScriptRoot '../builds/telemetry/@telemetry' }
. "$PSScriptRoot/autotest_heavy_metrics.ps1"
. "$PSScriptRoot/autotest_heavy_collection.ps1"

function Wait-Arma3Exit {
    param([int]$TargetPid = 0, [int]$TimeoutSec = 30)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $procs = @(Get-Process -Name arma3_x64 -ErrorAction SilentlyContinue)
        if ($procs.Count -eq 0) { return }
        if ($TargetPid -gt 0 -and ((Get-Date) -gt $deadline.AddSeconds(-15))) {
            $mine = $procs | Where-Object { $_.Id -eq $TargetPid }
            if ($mine) {
                Stop-Process -Id $TargetPid -Force -ErrorAction SilentlyContinue
            }
        }
        Start-Sleep -Milliseconds 500
    }
}

function Get-LocalModPath([string]$Path) {
    $item = Get-Item -LiteralPath $Path
    if (-not $item.PSIsContainer -or $item.FullName -match '[";]') { throw "Pasta de mod invalida: $Path" }
    $item.FullName
}

function Invoke-HeavyLocalModRun {
    param([string]$Label, [string[]]$Mods, [string]$DllLogDir)

    if (Get-Process -Name arma3_x64 -ErrorAction SilentlyContinue) { throw 'Arma 3 ja esta em execucao' }
    $profiles = Join-Path $runDir "$Label/profiles"
    $null = New-Item -ItemType Directory -Path $profiles
    $arguments = '-noLauncher -useBE=0 -noPause -skipIntro -noSplash -window -xres=960 -yres=540 -enableHT -cpuCount=12 -exThreads=7 -hugePages -filePatching ' +
        '-profiles="' + $profiles + '" -name=TelemetryBenchmark -init=playMission[\"\",\"a3perf_heavy.Altis\"] -mod="' + ($Mods -join ';') + '"'
    $result = [ordered]@{
        Label=$Label; Mods=$Mods; Profiles=$profiles; Pid=$null; Rpt=$null; DllLog=$null; RptStarted=Get-Date
        WindowStart=$null; WindowEnd=$null; AvgFps=$null; AvgMinFps=$null; Ticks=0; UnitsObserved=@()
        P95Ms=$null; CoverageRatio=0.0; FrameSamples=0; CpuPct=$null; ThreadCpu=$null; ThreadCpuError=$null
        PresentCpu=$null; Crash=$false; Early=$false; TelemetryError=''; CoreReady=$false; RuntimeSamples=0
        InterceptLoadingPlugin=$false; InterceptPreStart=$false; UsensNativeLines=0; UsensPrioritySubmitLines=0
        Err=$null; Wrn=$null; NativeFaultLines=$null; MaxUnitMs=$null; MaxUnitWindows=$null
    }
    $process = $null
    try {
        $process = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $Arma3Dir -PassThru -WindowStyle $WindowStyle
        $result.Pid = $process.Id
        $expectedLog = if ($DllLogDir) { Join-Path $DllLogDir "a3perf_$($process.Id).log" }
        $deadline = $result.RptStarted.AddSeconds($BootTimeoutSec)
        $ready = $false
        while ((Get-Date) -lt $deadline) {
            if ($process.HasExited) { throw "Jogo encerrou durante boot: $($process.ExitCode)" }
            $rpt = Get-ChildItem -LiteralPath $profiles -Recurse -File -Filter 'Arma3_x64_*.rpt' |
                Sort-Object LastWriteTime -Descending | Select-Object -First 1
            if ($rpt) {
                $result.Rpt = $rpt.FullName
                $live = Select-String -LiteralPath $rpt.FullName -Pattern 'A3PERF_HEAVY_LIVE:' -Quiet
                $frameReady = Select-String -LiteralPath $rpt.FullName -Pattern 'A3PERF_HEAVY_FRAMES:' -Quiet
                if ($live -and $frameReady) {
                    if (-not $expectedLog) { $ready = $true; break }
                    if ((Test-Path -LiteralPath $expectedLog -PathType Leaf) -and
                        (Select-String -LiteralPath $expectedLog -Pattern '\[Core\] a3perf core ready\b' -Quiet)) {
                        $result.DllLog = $expectedLog
                        $ready = $true
                        break
                    }
                }
            }
            Start-Sleep -Seconds 2
        }
        if (-not $ready) { throw 'Timeout aguardando LIVE, lotes de frames e, no candidato, core no log do PID' }
        Start-Sleep -Seconds $WarmupSec
        if ($process.HasExited) { throw 'Jogo encerrou durante aquecimento' }
        $startThreads = $null
        try { $startThreads = Get-HeavyThreadCpuSnapshot -Process $process }
        catch { $result.ThreadCpuError = $_.Exception.Message }
        $process.Refresh()
        $startCpu = $process.TotalProcessorTime.TotalMilliseconds
        $result.WindowStart = Get-Date
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $durationMs = $MeasureSec * 1000.0
        while ($clock.Elapsed.TotalMilliseconds -lt $durationMs) {
            if ($process.HasExited) { break }
            $remaining = $durationMs - $clock.Elapsed.TotalMilliseconds
            if ($remaining -gt 0) { Start-Sleep -Milliseconds ([int][math]::Min(1000, [math]::Ceiling($remaining))) }
        }
        $result.WindowEnd = Get-Date
        $clock.Stop()
        $result.Early = $process.HasExited
        if (-not $result.Early) {
            $process.Refresh()
            $result.CpuPct = [math]::Round(100 * ($process.TotalProcessorTime.TotalMilliseconds - $startCpu) / $clock.Elapsed.TotalMilliseconds / 12, 1)
            if ($startThreads) {
                try {
                    $endThreads = Get-HeavyThreadCpuSnapshot -Process $process
                    $result.ThreadCpu = Get-HeavyThreadCpuUsage -Start $startThreads -End $endThreads
                } catch {
                    $result.ThreadCpuError = $_.Exception.Message
                }
            }
        }
    } catch {
        $result.TelemetryError = $_.Exception.Message
    } finally {
        if ($process -and -not $process.HasExited) {
            $null = $process.CloseMainWindow()
            if (-not $process.WaitForExit(20000)) {
                Stop-Process -InputObject $process -Force -ErrorAction SilentlyContinue
                $null = $process.WaitForExit(10000)
            }
        }
        $targetPid = if ($process) { $process.Id } else { 0 }
        Wait-Arma3Exit -TargetPid $targetPid -TimeoutSec 30
    }

    try {
        if ($result.Rpt) {
            $result.Crash = Select-String -LiteralPath $result.Rpt -Pattern 'Exception code|Fault time' -Quiet
            $result.InterceptLoadingPlugin = Select-String -LiteralPath $result.Rpt -Pattern 'Intercept Loading Plugin:\s*a3perf\b' -Quiet
        }
        if ($result.WindowEnd) {
            $ticks = Read-HeavyTimedRptWindow -Path $result.Rpt -RptStarted $result.RptStarted -WindowStart $result.WindowStart -WindowEnd $result.WindowEnd
            $frames = Read-HeavyFrameWindow -Path $result.Rpt -WindowStart $result.WindowStart -WindowEnd $result.WindowEnd
            foreach ($key in 'AvgFps', 'AvgMinFps', 'Ticks', 'UnitsObserved') { $result[$key] = $ticks.$key }
            foreach ($key in 'P95Ms', 'CoverageRatio', 'FrameSamples') { $result[$key] = $frames.$key }
        }
        if ($result.DllLog) {
            $result.PresentCpu = Get-HeavyPresentCpu $result.DllLog $result.ThreadCpu $result.Pid
            $dll = Read-HeavyDllTelemetry -Path $result.DllLog
            $result.InterceptPreStart = Select-String -LiteralPath $result.DllLog -Pattern '\bpre_start \(Intercept active\)' -Quiet
            $result.UsensNativeLines = @(Select-String -LiteralPath $result.DllLog -Pattern '\[UsensNative12T\]').Count
            $result.UsensPrioritySubmitLines = @(Select-String -LiteralPath $result.DllLog -Pattern '\[UsensSchedule\].*\bpriority_submits=[1-9]\d*/').Count
            $result.Err = $dll.Errors
            $result.Wrn = $dll.Warnings
            foreach ($key in 'CoreReady', 'RuntimeSamples', 'NativeFaultLines', 'MaxUnitMs', 'MaxUnitWindows') {
                $result[$key] = $dll.$key
            }
            $result.QuarantineVerified = Test-HeavyQuarantineEvidence $dll
            if (($SensorMode -in @('Quarantine','SafeNative')) -and $result.QuarantineVerified -and $result.RuntimeSamples -lt 1) {
                $result.RuntimeSamples = $dll.QuarantineSamples
            }
        }
    } catch {
        $result.TelemetryError = (@($result.TelemetryError, $_.Exception.Message) | Where-Object { $_ }) -join ' | '
    }
    [pscustomobject]$result
}

$Arma3Dir = Get-LocalModPath $Arma3Dir
$exe = Join-Path $Arma3Dir 'arma3_x64.exe'
$installedInit = Join-Path $Arma3Dir 'Missions/a3perf_heavy.Altis/init.sqf'
$candidatePath = Get-LocalModPath $CandidateMod
$telemetryPath = Get-LocalModPath $TelemetryMod
foreach ($required in $exe, $installedInit, "$candidatePath/intercept/a3perf_x64.dll", "$candidatePath/addons/a3perf_core.pbo", "$telemetryPath/addons/a3perf_telemetry.pbo") {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) { throw "Arquivo obrigatorio ausente: $required" }
}
if (Get-Process -Name arma3_x64 -ErrorAction SilentlyContinue) { throw 'Arma 3 ja esta em execucao' }
$sharedMods = @($telemetryPath)
if ($CbaMod) { $sharedMods += Get-LocalModPath $CbaMod }
foreach ($path in $AdditionalMods) { $sharedMods += Get-LocalModPath $path }
if ($candidatePath -in $sharedMods) { throw 'O mod candidato deve aparecer somente na rodada B' }

$root = Split-Path $PSScriptRoot -Parent
$runDir = Join-Path $root ('builds/validation/local_mod_ab_' + (Get-Date -Format 'yyyyMMdd_HHmmss_fff') + '_' + $PID)
$stagedMod = Join-Path $runDir 'candidate/@a3perf'
$stagedIntercept = Join-Path $stagedMod 'intercept'
$null = New-Item -ItemType Directory -Path $stagedIntercept
Get-ChildItem -LiteralPath $candidatePath -Force | Where-Object Name -ne 'intercept' |
    Copy-Item -Destination $stagedMod -Recurse
Get-ChildItem -LiteralPath "$candidatePath/intercept" -Force | Where-Object Name -ne 'logs' |
    Copy-Item -Destination $stagedIntercept -Recurse
$logDir = Join-Path $stagedMod 'intercept/logs'
$pair = [ordered]@{
    SensorMode=$SensorMode
    Baseline=$null; Candidate=$null; MeasureSec=$MeasureSec; WarmupSec=$WarmupSec
    InstalledInitSha256=(Get-FileHash -LiteralPath $installedInit -Algorithm SHA256).Hash
    CandidateDllSha256=(Get-FileHash -LiteralPath "$stagedMod/intercept/a3perf_x64.dll" -Algorithm SHA256).Hash
    TelemetryPboSha256=(Get-FileHash -LiteralPath "$telemetryPath/addons/a3perf_telemetry.pbo" -Algorithm SHA256).Hash
    InstalledInitSha256After=$null
}
$pairPath = Join-Path $runDir 'pair.json'
try {
    $pair.Baseline = Invoke-HeavyLocalModRun -Label 'A_BASELINE' -Mods $sharedMods
    $pair.Candidate = Invoke-HeavyLocalModRun -Label 'B_CANDIDATE' -Mods ($sharedMods + $stagedMod) -DllLogDir $logDir
    foreach ($run in $pair.Baseline, $pair.Candidate) {
        $errors = @($run.TelemetryError)
        if ($run.CoverageRatio -lt 0.8 -or $run.P95Ms -le 0) {
            $errors += 'telemetria de frames insuficiente'
        }
        if ($run.Label -eq 'A_BASELINE' -and $run.InterceptLoadingPlugin) {
            $errors += 'RPT indica carregamento de a3perf no baseline'
        }
        if ($run.Label -eq 'B_CANDIDATE' -and ($SensorMode -in @('Quarantine','SafeNative')) -and
            (-not $run.InterceptLoadingPlugin -or -not $run.InterceptPreStart -or -not $run.QuarantineVerified)) {
            $errors += 'quarentena/modo nativo seguro sem evidencia de execucao isolada'
        }
        if ($run.Label -eq 'B_CANDIDATE' -and $SensorMode -eq 'Native12T' -and
            (-not $run.InterceptLoadingPlugin -or -not $run.InterceptPreStart -or
            $run.UsensNativeLines -lt 1 -or $run.UsensPrioritySubmitLines -lt 1)) {
            $errors += 'faltam evidencias de carregamento Intercept, atividade UsensNative12T ou envios prioritarios'
        }
        $run.TelemetryError = ($errors | Where-Object { $_ }) -join ' | '
    }
} finally {
    $pair.InstalledInitSha256After = (Get-FileHash -LiteralPath $installedInit -Algorithm SHA256).Hash
    $pair | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $pairPath -Encoding utf8
    Write-Host "Par JSON em $pairPath"
}

$failures = @(Get-HeavyAbFailures -Baseline $pair.Baseline -Candidate $pair.Candidate -MinimumTicks 2)
foreach ($run in $pair.Baseline, $pair.Candidate) {
    Write-Host "$($run.Label) PID=$($run.Pid) p95=$($run.P95Ms)ms cobertura=$($run.CoverageRatio) threads=$($run.ThreadCpu.Threads.Count)"
}
foreach ($failure in $failures) { Write-Host "FAIL $failure" }
if ($failures.Count) { exit 2 }
