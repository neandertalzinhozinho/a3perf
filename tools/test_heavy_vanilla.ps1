<# Vanilla telemetry smoke test. Uses a separate mission copy and profile directory.
   Never edits the game installation or the user's existing profile; never injects. #>
param(
    [string]$Arma3Dir = 'D:\STEAM\steamapps\common\Arma 3',
    [ValidateRange(1, 600)][int]$BootTimeoutSec = 180,
    [ValidateRange(0, 120)][int]$WarmupSec = 25,
    [switch]$InstalledMission,
    [switch]$ModMission,
    [string[]]$AdditionalMods = @()
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/autotest_heavy_metrics.ps1"
. "$PSScriptRoot/autotest_heavy_collection.ps1"
if (Get-Process -Name arma3_x64 -ErrorAction SilentlyContinue) { throw 'Arma 3 ja esta em execucao' }
$root = Split-Path $PSScriptRoot -Parent
$runDir = Join-Path $root ('builds\validation\vanilla_' + (Get-Date -Format 'yyyyMMdd_HHmmss_fff'))
$mission = Join-Path $runDir 'a3perf_heavy.Altis'
$modRoot = Join-Path $runDir '@telemetry'
if ($ModMission) { $mission = Join-Path $modRoot 'Missions\a3perf_instrumented.Altis' }
$profiles = Join-Path $runDir 'profiles'
$null = New-Item -ItemType Directory -Path $mission, $profiles
Get-ChildItem -LiteralPath "$PSScriptRoot/autotest_heavy" -File | Copy-Item -Destination $mission
$sourceHash = (Get-FileHash -LiteralPath "$PSScriptRoot/autotest_heavy/init.sqf" -Algorithm SHA256).Hash
$installedInit = Join-Path $Arma3Dir 'Missions\a3perf_heavy.Altis\init.sqf'
$installedHash = if (Test-Path -LiteralPath $installedInit) { (Get-FileHash -LiteralPath $installedInit -Algorithm SHA256).Hash }
$record = [ordered]@{ Passed=$false; Mission=$mission; SourceInitSha256=$sourceHash; InstalledInitSha256Before=$installedHash; MeasureSec=60 }
$process = $null
try {
    $missionArgument = if ($InstalledMission) { 'a3perf_heavy.Altis' } elseif ($ModMission) { 'a3perf_instrumented.Altis' } else { $mission }
    $arguments = '-noLauncher -useBE=0 -noPause -skipIntro -noSplash -window -xres=960 -yres=540 -enableHT -cpuCount=12 -exThreads=7 -hugePages -filePatching ' +
        '-profiles="' + $profiles + '" -name=TelemetryVanilla -init=playMission[\"\",\"' + $missionArgument + '\"]'
    $mods = @($AdditionalMods)
    if ($ModMission) { $mods += $modRoot }
    if ($mods.Count) { $arguments += ' -mod="' + ($mods -join ';') + '"' }
    $record.InstalledMission = [bool]$InstalledMission
    $record.ModMission = [bool]$ModMission
    $record.Arguments = $arguments
    $started = Get-Date
    $process = Start-Process -FilePath (Join-Path $Arma3Dir 'arma3_x64.exe') -ArgumentList $arguments -WorkingDirectory $Arma3Dir -WindowStyle Hidden -PassThru
    $record.Pid = $process.Id
    $deadline = $started.AddSeconds($BootTimeoutSec)
    $rpt = $null
    while ((Get-Date) -lt $deadline) {
        if ($process.HasExited) { throw "Jogo encerrou durante boot: $($process.ExitCode)" }
        $rpt = Get-ChildItem -LiteralPath $profiles -Recurse -File -Filter '*.rpt' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if ($rpt -and (Select-String -LiteralPath $rpt.FullName -Pattern 'A3PERF_HEAVY_LIVE:' -Quiet)) {
            $collectorReady = -not $AdditionalMods.Count -or (Select-String -LiteralPath $rpt.FullName -Pattern 'A3PERF_TELEMETRY_READY' -Quiet)
            if ($collectorReady) { break }
        }
        $rpt = $null
        Start-Sleep -Seconds 2
    }
    if (-not $rpt) { throw 'Timeout aguardando LIVE da missao selecionada' }
    $record.Rpt = $rpt.FullName
    Start-Sleep -Seconds $WarmupSec
    $windowStart = Get-Date
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt 60) {
        if ($process.HasExited) { throw 'Jogo encerrou durante medicao' }
        $remainingMs = [math]::Ceiling(60000 - $clock.Elapsed.TotalMilliseconds)
        if ($remainingMs -gt 0) { Start-Sleep -Milliseconds ([int][math]::Min(1000, $remainingMs)) }
    }
    $windowEnd = Get-Date
    $record.WindowStart = $windowStart.ToString('o')
    $record.WindowEnd = $windowEnd.ToString('o')
    $record.ElapsedMs = $clock.Elapsed.TotalMilliseconds
    # Flush logging on normal exit, retaining only frames inside the recorded window.
    $null = $process.CloseMainWindow()
    if (-not $process.WaitForExit(20000)) { Stop-Process -Id $process.Id -Force; $null = $process.WaitForExit(10000) }
    $record.Frames = Read-HeavyFrameWindow -Path $rpt.FullName -WindowStart $windowStart -WindowEnd $windowEnd
    $record.Ticks = Read-HeavyTimedRptWindow -Path $rpt.FullName -RptStarted $started -WindowStart $windowStart -WindowEnd $windowEnd
    $record.Crash = [bool](Select-String -LiteralPath $rpt.FullName -Pattern 'Exception code|Fault time' -Quiet)
    $record.TelemetryReady = [bool](Select-String -LiteralPath $rpt.FullName -Pattern 'A3PERF_TELEMETRY_READY' -Quiet)
    $record.Passed = -not $record.Crash -and $record.Frames.FrameSamples -gt 0 -and $record.Frames.P95Ms -gt 0 -and $record.Frames.CoverageRatio -ge 0.8
} catch {
    $record.Failure = $_.Exception.Message
} finally {
    if ($process -and -not $process.HasExited) { Stop-Process -Id $process.Id -Force; $null = $process.WaitForExit(10000) }
    $record.InstalledInitSha256After = if (Test-Path -LiteralPath $installedInit) { (Get-FileHash -LiteralPath $installedInit -Algorithm SHA256).Hash }
    $record.InstallationUnchanged = $record.InstalledInitSha256Before -eq $record.InstalledInitSha256After
    $record | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $runDir 'result.json') -Encoding utf8
}
$record | ConvertTo-Json -Depth 8
if (-not $record.Passed) { exit 2 }
