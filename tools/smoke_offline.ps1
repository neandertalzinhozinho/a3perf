param(
    [string]$BuildDir = (Join-Path $PSScriptRoot '../build_v0928'),
    [switch]$SkipUiTest
)
$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$dll = Join-Path $build 'a3perf_x64.dll'
$exe = Join-Path $build 'a3perf_launcher.exe'

if (-not (Test-Path -LiteralPath $dll)) { throw "DLL ausente: $dll" }
if (-not (Test-Path -LiteralPath $exe)) { throw "Launcher ausente: $exe" }

# 1. Binary contract guards on a3perf_x64.dll (quarantine + NativeHC full SQF + CCX0 Lock)
$dllBin = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($dll))
if (-not $dllBin.Contains('EXP-1 quarantined: native sensor order') -or
    $dllBin.Contains('EXP-1 diag: primeiro submit')) {
    throw 'DLL Release sem a assinatura esperada de quarentena EXP-1'
}
$requiredDllMarkers = @(
    'Auto-Unlock Host LAN',
    'Host CCX0 Lock ATIVO',
    'Grupos IA ativos nos HCs',
    '(_n*10000)+({groupOwner _x>2}count allGroups)',
    'a3p_hc_t',
    'PresentWait=',
    'SessionSummary',
    'Paused/NoFrames',
    'RAM(Host=',
    'GJobManager::GetWorkerCount hook DESATIVADO',
    'v0.9.26 sem cap P0',
    'babe_ai_em_fnc_noclipmain',
    'DualRoute',
    'PID(Obj=',
    'FrustCull=',
    'DedicatedCCX1',
    'Pre-Boot CCX0 Ativo'
)
foreach ($m in $requiredDllMarkers) {
    if (-not $dllBin.Contains($m)) {
        throw "DLL Release sem marcador critico (possivel truncamento/regressao): $m"
    }
}
foreach ($forbiddenDll in @('GJobManager::GetWorkerCount hook ativo', 'CCX0 Worker Cap ATIVO')) {
    if ($dllBin.Contains($forbiddenDll)) {
        throw "DLL Release ainda contem hook P0 GetWorkerCount desativado na v0.9.26: $forbiddenDll"
    }
}

# 2. Binary contract guards on a3perf_launcher.exe (Auto-HC + clean UI without removed clutter)
$exeBin = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe))
foreach ($m in @('Auto-HC:', 'Ativar Ponte SP -> HC', 'MULTI-CORE HC UNIVERSAL')) {
    if (-not $exeBin.Contains($m)) {
        throw "Launcher EXE sem marcador esperado: $m"
    }
}
foreach ($forbidden in @('PERFIS TATICOS', 'Mods Auto-Clonados', 'Benchmark A/B')) {
    if ($exeBin.Contains($forbidden)) {
        throw "Launcher EXE ainda contem elemento removido da UI: $forbidden"
    }
}

# 3. PowerShell parser & offline A/B metric suites
$errors = $null
$null = [Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $PSScriptRoot 'autotest_heavy_local_mod_ab.ps1'), [ref]$null, [ref]$errors)
if ($errors) { throw $errors[0] }
foreach ($suite in 'metrics','collection') {
    & (Join-Path $PSScriptRoot "test_autotest_heavy_$suite.ps1")
    if ($LASTEXITCODE) { throw "Falha na suite PowerShell: $suite" }
}

# 4. Full CTest suite (10/10 by default, or 9/10 with -SkipUiTest)
$ctest = Join-Path $PSScriptRoot 'cmake/bin/ctest.exe'
$filter = if ($SkipUiTest) { '^Phase(1|2|4|5|6|7|8|9|10)_' } else { '^Phase(1|2|3|4|5|6|7|8|9|10)_' }
$expectedCount = if ($SkipUiTest) { 9 } else { 10 }
$list = & $ctest --test-dir $build -N -R $filter
$actualCount = @($list | Where-Object { $_ -match 'Test\s+#\d+:' }).Count
if ($LASTEXITCODE -or $actualCount -ne $expectedCount) {
    throw "Esperados $expectedCount testes offline, encontrados $actualCount"
}
& $ctest --test-dir $build -R $filter --output-on-failure --no-tests=error
if ($LASTEXITCODE) { throw 'Falha nos CTests offline' }

Write-Host "[PASS] smoke_offline.ps1: DLL + Launcher markers + PS suites + $expectedCount/$expectedCount CTests OK!"
Get-FileHash -LiteralPath $dll
Get-FileHash -LiteralPath $exe
