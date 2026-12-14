param(
    [int]$Workers = 8,
    [string]$MasterI64 = "d:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\arma3_154245.i64",
    [string]$OutDir = "d:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted",
    [string]$IdatExe = "D:\TOOLS\IDA\idat.exe"
)

$ErrorActionPreference = 'Stop'
$swTotal = [Diagnostics.Stopwatch]::StartNew()

if (-not (Test-Path -LiteralPath $MasterI64)) { throw "Banco IDA ausente: $MasterI64" }
if (-not (Test-Path -LiteralPath $IdatExe)) { throw "idat.exe ausente: $IdatExe" }

New-Item -ItemType Directory -Path $OutDir, "$OutDir\shards", "$OutDir\decompiled", "$OutDir\logs" -Force | Out-Null
$poolRoot = Join-Path $env:TEMP ("a3perf_ida_pool_" + $PID)
New-Item -ItemType Directory -Path $poolRoot -Force | Out-Null

$stage1Script = Join-Path $PSScriptRoot "re_stage1_global_map.py"
$stage2Script = Join-Path $PSScriptRoot "re_stage2_decompile_worker.py"

try {
    Write-Host "[1/4] Preparando copia w0 e iniciando Stage 1 (RTTI + Vtables + Locks/TLS + SQF + Callgraph)..."
    $w0Dir = Join-Path $poolRoot "w0"
    New-Item -ItemType Directory -Path $w0Dir -Force | Out-Null
    $w0Db = Join-Path $w0Dir "work.i64"
    Copy-Item -LiteralPath $MasterI64 -Destination $w0Db -Force

    $env:A3RE_OUT_DIR = $OutDir
    $env:A3RE_NUM_SHARDS = [string]$Workers
    $stage1Log = Join-Path "$OutDir\logs" "stage1.log"

    $pStage1 = Start-Process -FilePath $IdatExe -ArgumentList @("-A", "-S`"$stage1Script`"", "-L`"$stage1Log`"", "`"$w0Db`"") -PassThru -WindowStyle Hidden
    try { $pStage1.PriorityClass = [Diagnostics.ProcessPriorityClass]::BelowNormal } catch {}

    # Overlap disk I/O: copy w1..w(N-1) while Stage 1 is analyzing in w0!
    Write-Host "[2/4] Clonando $($Workers - 1) bancos temporarios em paralelo durante o Stage 1..."
    for ($i = 1; $i -lt $Workers; $i++) {
        $wiDir = Join-Path $poolRoot "w$i"
        New-Item -ItemType Directory -Path $wiDir -Force | Out-Null
        Copy-Item -LiteralPath $MasterI64 -Destination (Join-Path $wiDir "work.i64") -Force
    }

    $pStage1.WaitForExit()
    $metaPath = Join-Path $OutDir "worklist_meta.json"
    if (-not (Test-Path -LiteralPath $metaPath)) {
        throw "Stage 1 falhou (worklist_meta.json nao gerado). Verifique $stage1Log"
    }
    $meta = Get-Content -LiteralPath $metaPath -Raw | ConvertFrom-Json
    Write-Host ("Stage 1 concluido em {0}s: {1} funcoes na worklist divididas em {2} shards ({3})" -f `
        $meta.total_stage1_sec, $meta.total_worklist_functions, $Workers, ($meta.shard_counts -join ','))

    # Refresh w0 copy cleanly because qexit(0) leaves unpacked .id0/.id1 files
    Remove-Item -Path "$w0Dir\*" -Force -ErrorAction SilentlyContinue
    Copy-Item -LiteralPath $MasterI64 -Destination $w0Db -Force

    Write-Host "[3/4] Disparando $Workers instancias Hex-Rays em paralelo (prioridade BelowNormal = 100% do headroom livre da CPU)..."
    $swDecomp = [Diagnostics.Stopwatch]::StartNew()
    $procs = @()
    for ($i = 0; $i -lt $Workers; $i++) {
        $wiDb = Join-Path $poolRoot "w$i\work.i64"
        $wiLog = Join-Path "$OutDir\logs" "worker_$i.log"
        $env:A3RE_SHARD_ID = [string]$i
        $p = Start-Process -FilePath $IdatExe -ArgumentList @("-A", "-S`"$stage2Script`"", "-L`"$wiLog`"", "`"$wiDb`"") -PassThru -WindowStyle Hidden
        try { $p.PriorityClass = [Diagnostics.ProcessPriorityClass]::BelowNormal } catch {}
        $procs += [pscustomobject]@{ Id = $i; Proc = $p }
    }

    foreach ($entry in $procs) {
        $entry.Proc.WaitForExit()
    }
    $swDecomp.Stop()

    Write-Host "[4/4] Consolidando resultados dos $Workers workers e ranking de paralelizacao (E7)..."
    $allResults = New-Object System.Collections.Generic.List[object]
    $totOk = 0
    $totFail = 0
    for ($i = 0; $i -lt $Workers; $i++) {
        $resPath = Join-Path $OutDir "shard_result_$i.json"
        if (-not (Test-Path -LiteralPath $resPath)) {
            throw "Resultado do worker $i ausente ($resPath)"
        }
        $sr = Get-Content -LiteralPath $resPath -Raw | ConvertFrom-Json
        $totOk += [int]$sr.ok_count
        $totFail += [int]$sr.fail_count
        foreach ($r in $sr.results) { $allResults.Add($r) }
    }

    # E7: Rank loop-heavy functions without transitive locks/TLS
    $pureLoops = @($allResults | Where-Object {
        $_.decompile_ok -and $_.loops -gt 0 -and (-not $_.transitive_lock) -and (-not $_.transitive_tls)
    } | Sort-Object -Property @{Expression='size';Descending=$true})

    $master = [ordered]@{
        TotalWallSec = [math]::Round($swTotal.Elapsed.TotalSeconds, 1)
        DecompileWallSec = [math]::Round($swDecomp.Elapsed.TotalSeconds, 1)
        Workers = $Workers
        FunctionsDecompiledOk = $totOk
        FunctionsDecompiledFail = $totFail
        PureLockFreeLoopCandidatesCount = $pureLoops.Count
        TopPureLoopCandidates = @($pureLoops | Select-Object -First 60 rva, name, size, depth, loops, virtual_calls, global_writes, transitive_alloc, c_file)
    }
    $master | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $OutDir "engine_master_index.json") -Encoding utf8

    Write-Host ("CONCLUIDO em {0:N1}s totais (Hex-Rays paralelo: {1:N1}s): {2} funcoes descompiladas ({3} falhas), {4} candidatos puros com loop sem lock/TLS!" -f `
        $swTotal.Elapsed.TotalSeconds, $swDecomp.Elapsed.TotalSeconds, $totOk, $totFail, $pureLoops.Count)
} finally {
    Remove-Item -LiteralPath $poolRoot -Recurse -Force -ErrorAction SilentlyContinue
}
