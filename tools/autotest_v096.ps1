<#
.SYNOPSIS
  Autotest autonomo (sem clique humano): jogo vanilla + flags 12T de boot + missao VR/Altis com 240 IA,
  injeta a DLL via launcher --inject, mede CPU do processo, e valida o log
  (build detectada, hooks instalados, sem [ERR], sem crash no .rpt, FrameBudget).
#>
param(
    [int]$DurationSec = 150,
    [int]$BootTimeoutSec = 300,
    [string]$Arma3Dir = "D:\STEAM\steamapps\common\Arma 3",
    [string]$RepoRoot = "d:\PROJETOS\ARMA3PERFORMANCE",
    [string]$Build = "v0.9.6"
)
$ErrorActionPreference = "Continue"
$exe      = Join-Path $Arma3Dir "arma3_x64.exe"
$launcher = Join-Path $RepoRoot "builds\$Build\a3perf_launcher.exe"
$dll      = Join-Path $RepoRoot "builds\$Build\@a3perf\intercept\a3perf_x64.dll"
$logDir   = Join-Path $RepoRoot "builds\$Build\@a3perf\intercept\logs"
$resDir   = Join-Path $RepoRoot "builds\$Build\autotest"
function Fail($m){ Write-Host "FAIL: $m" -ForegroundColor Red; exit 2 }
if (Get-Process -Name arma3_x64 -EA SilentlyContinue) { Fail "arma3_x64.exe ja esta rodando" }
foreach($p in $exe,$launcher,$dll){ if(-not (Test-Path $p)){ Fail "nao encontrado: $p" } }
New-Item -ItemType Directory -Force $logDir,$resDir | Out-Null
if (-not (Test-Path (Join-Path $Arma3Dir "Missions\a3perf_autotest.Altis\mission.sqm"))) { Fail "missao a3perf_autotest.Altis ausente em Arma 3\Missions" }

$argStr = "-noLauncher -useBE=0 -skipIntro -noSplash -window -xres=960 -yres=540 -enableHT -cpuCount=12 -exThreads=7 -hugePages -filePatching " + '-init=playMission[\"\",\"a3perf_autotest.Altis\"]'
$before = @(Get-ChildItem $logDir -Filter "a3perf_*.log" -EA SilentlyContinue | % Name)
$t0 = Get-Date
$proc = Start-Process -FilePath $exe -ArgumentList $argStr -WorkingDirectory $Arma3Dir -PassThru
Write-Host "Jogo PID $($proc.Id) lancado"
function Get-Rpt { $d=Join-Path $env:LOCALAPPDATA "Arma 3"; @(Get-ChildItem $d -Filter "Arma3_x64_*.rpt" -EA SilentlyContinue | ? { $_.LastWriteTime -ge $t0.AddSeconds(-5) }) | sort LastWriteTime -desc | select -First 1 }
function Get-NewLog { @(Get-ChildItem $logDir -Filter "a3perf_*.log" -EA SilentlyContinue | ? { $before -notcontains $_.Name }) | sort LastWriteTime -desc | select -First 1 }

$spawned=$false; $dl=(Get-Date).AddSeconds($BootTimeoutSec)
while((Get-Date) -lt $dl){
  if($proc.HasExited){ Fail "jogo morreu no boot (exit=$($proc.ExitCode))" }
  $r=Get-Rpt
  if($r -and (Select-String -Path $r.FullName -Pattern "A3PERF_AUTOTEST: init.sqf spawnou" -Quiet -EA SilentlyContinue)){ $spawned=$true; break }
  Start-Sleep 5
}
if(-not $spawned){ if(-not $proc.HasExited){Stop-Process -Id $proc.Id -Force}; Fail "missao nao carregou em $BootTimeoutSec s" }
Write-Host "Missao carregada. Injetando..."
$inj = Start-Process -FilePath $launcher -ArgumentList "--inject $($proc.Id) `"$dll`"" -Wait -PassThru
Write-Host "inject exit=$($inj.ExitCode)"
if($inj.ExitCode -ne 0){ if(-not $proc.HasExited){Stop-Process -Id $proc.Id -Force}; Fail "injecao falhou" }

# warmup 40s, depois amostra CPU por thread durante a janela
Start-Sleep 40
$proc.Refresh()
$s0 = @{}; foreach($t in $proc.Threads){ $s0[$t.Id]=$t.TotalProcessorTime.TotalMilliseconds }
$c0=$proc.TotalProcessorTime.TotalMilliseconds; $w0=Get-Date
$end=(Get-Date).AddSeconds($DurationSec); $early=$false
while((Get-Date) -lt $end){ if($proc.HasExited){$early=$true;break}; Start-Sleep 5 }
$cpuPct=0; $thrRows=@()
if(-not $early){
  $proc.Refresh(); $wall=((Get-Date)-$w0).TotalMilliseconds
  $cpuPct=[math]::Round((($proc.TotalProcessorTime.TotalMilliseconds-$c0)/$wall)*100/12,1)
  foreach($t in $proc.Threads){ if($s0.ContainsKey($t.Id)){ $d=$t.TotalProcessorTime.TotalMilliseconds-$s0[$t.Id]; if($d -gt 500){ $thrRows += [pscustomobject]@{Tid=$t.Id;CpuPct=[math]::Round($d/$wall*100,1)} } } }
}
if(-not $proc.HasExited){ $null=$proc.CloseMainWindow(); if(-not $proc.WaitForExit(20000)){ Stop-Process -Id $proc.Id -Force; $null=$proc.WaitForExit(10000) } }
Start-Sleep 3
$log=Get-NewLog; if(-not $log){ Fail "log da DLL nao encontrado" }
$txt=Get-Content $log.FullName -Raw
$rpt=Get-Rpt
$fault = $rpt -and (Select-String -Path $rpt.FullName -Pattern "Exception code|Fault time" -Quiet -EA SilentlyContinue)
$err=([regex]::Matches($txt,"\[ERR\]")).Count; $wrn=([regex]::Matches($txt,"\[WRN\]")).Count
$fb=@(Select-String -Path $log.FullName -Pattern "FrameBudget")
$tot=@(); foreach($m in $fb){ if($m.Line -match "Total=([0-9.]+)ms"){ $tot+=[double]$Matches[1] } }
$avg=0;$p95=0; if($tot.Count){ $avg=[math]::Round(($tot|measure -Average).Average,2); $p95=[math]::Round(($tot|sort)[[int]([math]::Floor($tot.Count*0.95))],2) }
$build=[regex]::Match($txt,"build detectada[^\r\n]*").Value
$report=@()
$report+="log: $($log.FullName)"
$report+="build: $build"
$report+="CPU total (12T) na janela: $cpuPct %  | threads >0.5s: $($thrRows.Count)"
$report+=($thrRows | sort CpuPct -desc | select -First 14 | % { "  tid $($_.Tid): $($_.CpuPct)%" })
$report+="FrameBudget: $($fb.Count) amostras, Total avg=$avg ms p95=$p95 ms"
$report+="ERR=$err WRN=$wrn crash(rpt)=$fault saida-precoce=$early"
$report+="--- hooks:"; $report+=@(Select-String -Path $log.FullName -Pattern "RV4Hooks|CPUUnlock|Hook " | select -First 25 | % { $_.Line.Trim() })
$report | Tee-Object -FilePath (Join-Path $resDir "autotest_$(Get-Date -f yyyyMMdd_HHmmss).txt")
if($fault){ Fail "crash no .rpt" }; if($early){ Fail "saida precoce" }; if($err -gt 0){ Fail "$err [ERR]" }
Write-Host "PASS" -ForegroundColor Green; exit 0
