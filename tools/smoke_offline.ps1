param([string]$BuildDir = (Join-Path $PSScriptRoot '../build_offline_quarantine'))
$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDir).Path
$dll = Join-Path $build 'a3perf_x64.dll'
$binary = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($dll))
if (-not $binary.Contains('EXP-1 quarantined: native sensor order') -or
    $binary.Contains('EXP-1 diag: primeiro submit')) {
    throw 'DLL Release sem a assinatura esperada de quarentena'
}
$errors = $null
$null = [Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $PSScriptRoot 'autotest_heavy_local_mod_ab.ps1'), [ref]$null, [ref]$errors)
if ($errors) { throw $errors[0] }
foreach ($suite in 'metrics','collection') {
    & (Join-Path $PSScriptRoot "test_autotest_heavy_$suite.ps1")
}
$ctest = Join-Path $PSScriptRoot 'cmake/bin/ctest.exe'
$filter = '^Phase(1|2|4|5|6|7|9|10)_'
$list = & $ctest --test-dir $build -N -R $filter
if ($LASTEXITCODE -or @($list | Where-Object {$_ -match 'Test\s+#\d+:'}).Count -ne 8) {
    throw 'Esperados oito testes offline'
}
& $ctest --test-dir $build -R $filter --output-on-failure --no-tests=error
if ($LASTEXITCODE) { throw 'Falha nos testes offline' }
Get-FileHash -LiteralPath $dll
