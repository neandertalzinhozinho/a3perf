<#
.SYNOPSIS
  Autotest autonomo do A3Perf: lanca o Arma 3 (SP, sem BattlEye), carrega a missao
  a3perf_autotest.VR via -init=playMission, aguarda o log, mantem a missao rodando
  por -DurationSec e valida o log (EXP-1 pronto, sem breaker, sem [ERR]).
  Nao requer clique humano. Aborta se o jogo ja estiver aberto.
.EXAMPLE
  powershell -File tools\autotest_game.ps1 -DurationSec 120
#>
param(
    [int]$DurationSec = 120,
    [int]$BootTimeoutSec = 300,
    [string]$Arma3Dir = "D:\Steam\steamapps\common\Arma 3",
    [string]$RepoRoot = "D:\GAMBIARRAS\ARMA3CPUGAMG",
    [string]$CbaDir   = "D:\Steam\steamapps\workshop\content\107410\450814997"
)

$ErrorActionPreference = "Continue"
$exe      = Join-Path $Arma3Dir "arma3_x64.exe"
$modDir   = Join-Path $RepoRoot "dist\@a3perf"
$logDir   = Join-Path $modDir "intercept\logs"
$missionsDir = Join-Path $Arma3Dir "Missions"
$missionSrc = Join-Path $RepoRoot "tools\autotest_mission\a3perf_autotest.Altis"
$missionDst = Join-Path $missionsDir "a3perf_autotest.Altis"
$parPath  = Join-Path $env:TEMP "opencode\a3perf_autotest.par"

function Fail($msg) { Write-Host "FAIL: $msg" -ForegroundColor Red; exit 2 }

if (Get-Process -Name arma3_x64 -ErrorAction SilentlyContinue) {
    Fail "arma3_x64.exe ja esta rodando - autotest abortado (feche o jogo primeiro)."
}
if (-not (Test-Path $exe))     { Fail "arma3_x64.exe nao encontrado em $Arma3Dir" }
if (-not (Test-Path $modDir))  { Fail "@a3perf nao encontrado em $modDir" }
if (-not (Test-Path $logDir))  { New-Item -ItemType Directory -Force $logDir | Out-Null }

# Instala/atualiza a missao de autotest em Arma 3\Missions (playMission exige essa pasta)
New-Item -ItemType Directory -Force $missionDst | Out-Null
Copy-Item (Join-Path $missionSrc "mission.sqm") $missionDst -Force
Copy-Item (Join-Path $missionSrc "init.sqf")    $missionDst -Force
Write-Host "Missao instalada: $missionDst"

# Argumentos na linha de comando (sintaxe oficial: -init=playMission["","Nome.VR"] cru)
# CBA e obrigatorio: intercept_core.pbo (embutido no @a3perf) requer cba_xeh
$argStr = "-noLauncher -useBE=0 -skipIntro -noSplash -window -xres=960 -yres=540 -enableHT -exThreads=7 -filePatching -mod=`"$modDir;$CbaDir`" " + '-init=playMission[\"\",\"a3perf_autotest.Altis\"]'
Write-Host "Argumentos: $argStr"

$beforeLogs = @(Get-ChildItem $logDir -Filter "a3perf_*.log" -ErrorAction SilentlyContinue | ForEach-Object Name)
$t0 = Get-Date
Write-Host "Lancando arma3_x64.exe ..."
$proc = Start-Process -FilePath $exe -ArgumentList $argStr -WorkingDirectory $Arma3Dir -PassThru

function Get-NewLog {
    $cands = @(Get-ChildItem $logDir -Filter "a3perf_*.log" -ErrorAction SilentlyContinue |
               Where-Object { $beforeLogs -notcontains $_.Name -or $_.LastWriteTime -ge $t0.AddSeconds(-2) })
    if ($cands.Count -eq 0) { return $null }
    return ($cands | Sort-Object LastWriteTime -Descending | Select-Object -First 1)
}

# Fase 1: boot ate o EXP-1 armar (hooks instalados)
$booted = $false
$deadline = (Get-Date).AddSeconds($BootTimeoutSec)
while ((Get-Date) -lt $deadline) {
    if ($proc.HasExited) { Fail "jogo morreu durante o boot (exit=$($proc.ExitCode))" }
    $logNow = Get-NewLog
    if ($logNow -and (Select-String -Path $logNow.FullName -Pattern "EXP-1 v2 pronto" -Quiet -ErrorAction SilentlyContinue)) {
        $booted = $true; break
    }
    Start-Sleep -Seconds 5
}
if (-not $booted) {
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
    $msg = "timeout de boot (" + $BootTimeoutSec + "s) sem 'EXP-1 v2 pronto' no log"
    Fail $msg
}
$logNow = Get-NewLog
Write-Host "Boot OK: $($logNow.Name) - EXP-1 armado. Missao rodando por $DurationSec s ..."

function Get-Rpt {
    $dir = Join-Path $env:LOCALAPPDATA "Arma 3"
    $cands = @(Get-ChildItem $dir -Filter "Arma3_x64_*.rpt" -ErrorAction SilentlyContinue |
               Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-5) })
    if ($cands.Count -eq 0) { return $null }
    return ($cands | Sort-Object LastWriteTime -Descending | Select-Object -First 1)
}

# Fase 2: missao aberta (240 IA em alerta) - sobrevivencia sem crash / sem breaker
$missionEnd = (Get-Date).AddSeconds($DurationSec)
$crashed = $false
$loadFailed = $false
$earlyExit = $false
while ((Get-Date) -lt $missionEnd) {
    if ($proc.HasExited) { $earlyExit = $true; break }
    $rptNow = Get-Rpt
    if ($rptNow -and (Select-String -Path $rptNow.FullName -Pattern "Error in expression" -Quiet -ErrorAction SilentlyContinue)) {
        $loadFailed = $true; break
    }
    Start-Sleep -Seconds 10
}
# Saida precoce: crash real (bloco de excecao no .rpt) vs shutdown limpo (missao terminou/fechou)
if ($earlyExit) {
    $rptNow = Get-Rpt
    $isFault = $rptNow -and (Select-String -Path $rptNow.FullName -Pattern "Exception code|Fault time" -Quiet -ErrorAction SilentlyContinue)
    if ($isFault) { $crashed = $true }
}

# Fecha o jogo (gracioso, depois forca)
if (-not $proc.HasExited) {
    $null = $proc.CloseMainWindow()
    if (-not $proc.WaitForExit(20000)) {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
        $null = $proc.WaitForExit(10000)
    }
}
Start-Sleep -Seconds 3
$logNow = Get-NewLog
if (-not $logNow) { Fail "log do jogo nao encontrado em $logDir" }

# Assercoes sobre o log da sessao + RPT (missao realmente carregou?)
$txt = Get-Content $logNow.FullName -Raw
$hasReady   = $txt -match "EXP-1 v2 pronto"
$hasTrip    = $txt -match "AUTO-DESLIGADO"
$errCount   = ([regex]::Matches($txt, "\[ERR\]")).Count
$fbAll      = @(Select-String -Path $logNow.FullName -Pattern "FrameBudget")
$fbLines    = @($fbAll | Select-Object -Last 1)
$usensMax   = 0.0
foreach ($m in $fbAll) { if ($m.Line -match "uSens=([0-9.]+)ms") { $v = [double]$Matches[1]; if ($v -gt $usensMax) { $usensMax = $v } } }
# Modo Intercept: telemetria sai como [Intercept:ClientSP] (sem breakdown uSens)
$telLines   = @(Select-String -Path $logNow.FullName -Pattern "\[Intercept:ClientSP\]")
$dynMax     = 0
foreach ($m in (Select-String -Path $logNow.FullName -Pattern "groups_in=")) { if ($m.Line -match "groups_in=(\d+)") { $v = [int]$Matches[1]; if ($v -gt $dynMax) { $dynMax = $v } } }
$rptFinal   = Get-Rpt
$spawned    = $false
$rptErr     = @()
if ($rptFinal) {
    $spawned = Select-String -Path $rptFinal.FullName -Pattern "A3PERF_AUTOTEST: init.sqf spawnou" -Quiet -ErrorAction SilentlyContinue
    $rptErr  = @(Select-String -Path $rptFinal.FullName -Pattern "Error in expression" | Select-Object -First 3)
}
Write-Host "--- Autotest A3Perf ---"
Write-Host "log            : $($logNow.FullName)"
if ($rptFinal) { Write-Host "rpt            : $($rptFinal.FullName)" }
Write-Host "sobreviveu     : $(-not $crashed)"
Write-Host "EXP-1 pronto   : $hasReady"
Write-Host "missao carregou: $spawned (spawn 240 IA no init.sqf)"
Write-Host "FrameBudget    : $($fbAll.Count) amostras, uSens max = $usensMax ms"
Write-Host "Telem. Intercept: $($telLines.Count) amostras, DynSim groups_in max = $dynMax"
Write-Host "breaker tripou : $hasTrip"
Write-Host "linhas [ERR]   : $errCount"
if ($fbLines.Count -gt 0) { Write-Host "ultimo FrameBudget: $($fbLines[0].Line.Trim())" }
foreach ($e in $rptErr) { Write-Host "rpt erro       : $($e.Line.Trim())" }

if ($crashed)            { Fail "jogo crashou durante a missao (excecao no .rpt)" }
if ($earlyExit)          { Fail "jogo encerrou limpo antes do fim da missao (shutdown normal - missao terminou ou fechamento manual)" }
if ($loadFailed)         { Fail "missao nao carregou (erro de expressao no .rpt)" }
if (-not $hasReady)      { Fail "EXP-1 nao armou (sem 'EXP-1 v2 pronto')" }
if (-not $spawned)       { Fail "spawn do init.sqf nao encontrado no .rpt (missao nao executou)" }
if ($fbAll.Count -lt 3 -and $telLines.Count -lt 3) { Fail "telemetria insuficiente (FrameBudget=$($fbAll.Count), Intercept=$($telLines.Count))" }
if ($fbAll.Count -ge 3 -and $usensMax -le 0) { Fail "uSens sempre zero - sensores nao exercitados" }
if ($dynMax -lt 20)      { Fail "DynSim groups_in max = $dynMax (<20) - grupos de IA nao simulados" }
if ($hasTrip)            { Fail "breaker do EXP-1 tripou (fault em worker)" }
if ($errCount -gt 0)     { Fail "$errCount linhas [ERR] no log" }
Write-Host "PASS: boot + missao autonoma OK (sem intervencao humana)" -ForegroundColor Green
exit 0
