<#
.SYNOPSIS
  Autotest standalone (injetado): lanca o jogo SEM mods (sem autoload Intercept),
  carrega a missao Altis com 240 IA, injeta a3perf_x64.dll via launcher --inject
  (reproduz o fluxo manual) e valida engate do EXP-1 + telemetria uSens (FrameBudget).
  Aborta se o jogo ja estiver aberto.
.EXAMPLE
  powershell -File tools\autotest_standalone.ps1 -DurationSec 120
#>
param(
    [int]$DurationSec = 120,
    [int]$BootTimeoutSec = 300,
    [string]$Arma3Dir = "D:\Steam\steamapps\common\Arma 3",
    [string]$RepoRoot = "D:\GAMBIARRAS\ARMA3CPUGAMG"
)

$ErrorActionPreference = "Continue"
$exe        = Join-Path $Arma3Dir "arma3_x64.exe"
$launcher   = Join-Path $RepoRoot "build_clean\a3perf_launcher.exe"
$dll        = Join-Path $RepoRoot "dist\@a3perf\intercept\a3perf_x64.dll"
$logDir     = Join-Path $RepoRoot "dist\@a3perf\intercept\logs"
$missionsDir= Join-Path $Arma3Dir "Missions"
$missionSrc = Join-Path $RepoRoot "tools\autotest_mission\a3perf_autotest.Altis"
$missionDst = Join-Path $missionsDir "a3perf_autotest.Altis"

function Fail($msg) { Write-Host "FAIL: $msg" -ForegroundColor Red; exit 2 }

if (Get-Process -Name arma3_x64 -ErrorAction SilentlyContinue) { Fail "arma3_x64.exe ja esta rodando - abortado." }
if (-not (Test-Path $exe))      { Fail "arma3_x64.exe nao encontrado em $Arma3Dir" }
if (-not (Test-Path $launcher)) { Fail "launcher nao encontrado em $launcher (compile antes)" }
if (-not (Test-Path $dll))      { Fail "DLL nao encontrada em $dll" }
if (-not (Test-Path $logDir))   { New-Item -ItemType Directory -Force $logDir | Out-Null }

New-Item -ItemType Directory -Force $missionDst | Out-Null
Copy-Item (Join-Path $missionSrc "mission.sqm") $missionDst -Force
Copy-Item (Join-Path $missionSrc "init.sqf")    $missionDst -Force
Write-Host "Missao instalada: $missionDst"

$argStr = "-noLauncher -useBE=0 -skipIntro -noSplash -window -xres=960 -yres=540 -enableHT -exThreads=7 -filePatching " + '-init=playMission[\"\",\"a3perf_autotest.Altis\"]'
$beforeLogs = @(Get-ChildItem $logDir -Filter "a3perf_*.log" -ErrorAction SilentlyContinue | ForEach-Object Name)
$t0 = Get-Date
Write-Host "Lancando arma3_x64.exe (sem mods) ..."
$proc = Start-Process -FilePath $exe -ArgumentList $argStr -WorkingDirectory $Arma3Dir -PassThru

function Get-Rpt {
    $dir = Join-Path $env:LOCALAPPDATA "Arma 3"
    $cands = @(Get-ChildItem $dir -Filter "Arma3_x64_*.rpt" -ErrorAction SilentlyContinue |
               Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-5) })
    if ($cands.Count -eq 0) { return $null }
    return ($cands | Sort-Object LastWriteTime -Descending | Select-Object -First 1)
}
function Get-NewLog {
    $cands = @(Get-ChildItem $logDir -Filter "a3perf_*.log" -ErrorAction SilentlyContinue |
               Where-Object { $beforeLogs -notcontains $_.Name -or $_.LastWriteTime -ge $t0.AddSeconds(-2) })
    if ($cands.Count -eq 0) { return $null }
    return ($cands | Sort-Object LastWriteTime -Descending | Select-Object -First 1)
}

# Fase 1: missao vanilla carregada (spawn das 240 IA no .rpt)
$spawned = $false
$deadline = (Get-Date).AddSeconds($BootTimeoutSec)
while ((Get-Date) -lt $deadline) {
    if ($proc.HasExited) { Fail "jogo morreu antes da injecao (exit=$($proc.ExitCode))" }
    $rptNow = Get-Rpt
    if ($rptNow -and (Select-String -Path $rptNow.FullName -Pattern "A3PERF_AUTOTEST: init.sqf spawnou" -Quiet -ErrorAction SilentlyContinue)) {
        $spawned = $true; break
    }
    Start-Sleep -Seconds 5
}
if (-not $spawned) {
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
    Fail "spawn nao confirmado no .rpt em $BootTimeoutSec s (missao nao carregou)"
}
Write-Host "Missao carregada (240 IA). Injetando DLL via launcher --inject ..."
$inj = Start-Process -FilePath $launcher -ArgumentList "--inject $($proc.Id) `"$dll`"" -Wait -PassThru
Write-Host "inject exit=$($inj.ExitCode)"
if ($inj.ExitCode -ne 0) {
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
    Fail "injecao falhou (exit=$($inj.ExitCode))"
}

# Fase 2: DLL standalone ativa + EXP-1 engatado?
$diagSeen = $false; $bigSeen = $false
$deadline = (Get-Date).AddSeconds(120)
while ((Get-Date) -lt $deadline) {
    if ($proc.HasExited) { Fail "jogo morreu apos injecao" }
    $logNow = Get-NewLog
    if ($logNow) {
        if (Select-String -Path $logNow.FullName -Pattern "EXP-1 diag: 1a chamada" -Quiet -ErrorAction SilentlyContinue) { $diagSeen = $true }
        if (Select-String -Path $logNow.FullName -Pattern "primeiro submit ao pool" -Quiet -ErrorAction SilentlyContinue) { $bigSeen = $true }
        if ($diagSeen -and $bigSeen) { break }
    }
    Start-Sleep -Seconds 3
}
Write-Host "diag: primeira-chamada=$diagSeen submit-pool=$bigSeen. Fase de missao: $DurationSec s ..."
$missionEnd = (Get-Date).AddSeconds($DurationSec)
$earlyExit = $false
while ((Get-Date) -lt $missionEnd) {
    if ($proc.HasExited) { $earlyExit = $true; break }
    Start-Sleep -Seconds 10
}
if (-not $proc.HasExited) {
    $null = $proc.CloseMainWindow()
    if (-not $proc.WaitForExit(20000)) {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
        $null = $proc.WaitForExit(10000)
    }
}
Start-Sleep -Seconds 3
$logNow = Get-NewLog
if (-not $logNow) { Fail "log da DLL nao encontrado em $logDir apos injecao" }

$txt = Get-Content $logNow.FullName -Raw
$isStandalone = $txt -match "mode=Standalone-Injected"
$hasTrip      = $txt -match "AUTO-DESLIGADO"
$errCount     = ([regex]::Matches($txt, "\[ERR\]")).Count
$fbAll        = @(Select-String -Path $logNow.FullName -Pattern "FrameBudget")
$usensVals    = @()
foreach ($m in $fbAll) { if ($m.Line -match "uSens=([0-9.]+)ms") { $usensVals += [double]$Matches[1] } }
$usensAvg = 0.0; $usensMax = 0.0
if ($usensVals.Count -gt 0) {
    $usensAvg = [math]::Round(($usensVals | Measure-Object -Average).Average, 3)
    $usensMax = ($usensVals | Measure-Object -Maximum | Select-Object -ExpandProperty Maximum)
}
$rptFinal = Get-Rpt
$isFault  = $rptFinal -and (Select-String -Path $rptFinal.FullName -Pattern "Exception code|Fault time" -Quiet -ErrorAction SilentlyContinue)
$diagLines = @(Select-String -Path $logNow.FullName -Pattern "EXP-1 diag" | Select-Object -First 4)
Write-Host "--- Autotest Standalone ---"
Write-Host "log            : $($logNow.FullName)"
Write-Host "modo standalone: $isStandalone"
Write-Host "diag 1a chamada: $diagSeen | submit pool: $bigSeen"
foreach ($d in $diagLines) { Write-Host "  diag: $($d.Line.Trim())" }
Write-Host "FrameBudget    : $($fbAll.Count) amostras, uSens avg=$usensAvg ms max=$usensMax ms"
Write-Host "breaker tripou : $hasTrip | [ERR]: $errCount | crash(rpt): $isFault | saida precoce: $earlyExit"

if ($isFault)        { Fail "crash com excecao no .rpt" }
if ($earlyExit)      { Fail "jogo encerrou antes do fim da fase de missao" }
if (-not $isStandalone) { Fail "DLL nao subiu em modo Standalone-Injected" }
if (-not $diagSeen)  { Fail "hook WorldUpdateSens nunca disparou (sem diag de 1a chamada)" }
if (-not $bigSeen)   { Fail "nenhum submit ao pool registrado (EXP-1 nao engatou)" }
if ($fbAll.Count -lt 3) { Fail "telemetria FrameBudget insuficiente ($($fbAll.Count))" }
if ($usensMax -le 0) { Fail "uSens sempre zero" }
if ($hasTrip)        { Fail "breaker do EXP-1 tripou" }
if ($errCount -gt 0) { Fail "$errCount linhas [ERR]" }
Write-Host "PASS: standalone + EXP-1 engatado (uSens avg=$usensAvg ms max=$usensMax ms)" -ForegroundColor Green
exit 0
