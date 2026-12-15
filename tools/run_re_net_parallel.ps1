param([int]$Workers = 10)
$ErrorActionPreference = 'Stop'
$tAll = [Diagnostics.Stopwatch]::StartNew()
$i64Src = 'd:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\arma3_154245.i64'
$idat = 'D:\TOOLS\IDA\idat.exe'
$outDir = 'd:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted_net_full'
$poolDir = Join-Path $env:TEMP ("a3perf_net_pool_" + [guid]::NewGuid().ToString("N").Substring(0,8))
New-Item -ItemType Directory -Path $poolDir -Force | Out-Null
New-Item -ItemType Directory -Path "$outDir\logs" -Force | Out-Null

try {
  Write-Host "[Stage 1] Mapping 100% GNetworkManager + NetworkServer + HC + Mission..."
  $s1I64 = Join-Path $poolDir "stage1.i64"
  Copy-Item $i64Src $s1I64 -Force
  & $idat -A "-L$outDir\logs\stage1.log" "-Sd:\PROJETOS\ARMA3PERFORMANCE\tools\re_net_stage1_map.py" $s1I64
  if ($LASTEXITCODE -ne 0) { throw "Stage 1 failed: $LASTEXITCODE" }
  Remove-Item $s1I64 -Force -ErrorAction SilentlyContinue

  $meta = Get-Content "$outDir\net_stage1_meta.json" -Raw | ConvertFrom-Json
  Write-Host ("[Stage 1 OK] {0}s | GNet funcs={1} | Strings={2} | Total worklist={3}" -f $meta.elapsed_sec, $meta.gnet_unique_funcs, $meta.matched_strings_count, $meta.total_worklist_functions)

  Write-Host "[Stage 2] Preparing $Workers parallel .i64 worker copies..."
  $procs = @()
  for ($w = 0; $w -lt $Workers; $w++) {
    $wi64 = Join-Path $poolDir "w_$w.i64"
    Copy-Item $i64Src $wi64 -Force
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $idat
    $psi.Arguments = "-A `"-L$outDir\logs\worker_$w.log`" `"-Sd:\PROJETOS\ARMA3PERFORMANCE\tools\re_net_stage2_worker.py`" `"$wi64`""
    $psi.UseShellExecute = $false
    $psi.EnvironmentVariables["A3PERF_SHARD_ID"] = "$w"
    $p = [Diagnostics.Process]::Start($psi)
    $procs += $p
  }
  Write-Host "[Stage 2] All $Workers IDA workers launched in parallel! Waiting..."
  foreach ($p in $procs) { $p.WaitForExit() }

  $totOk = 0; $totFail = 0; $all9d0 = @(); $allOwn = @()
  for ($w = 0; $w -lt $Workers; $w++) {
    $rf = "$outDir\shard_result_$w.json"
    if (Test-Path $rf) {
      $r = Get-Content $rf -Raw | ConvertFrom-Json
      $totOk += $r.ok; $totFail += $r.fail
      $all9d0 += $r.hits_headless_or_9d0
      $allOwn += $r.hits_owner
    }
  }
  $summary = [ordered]@{
    TotalWallSec = [math]::Round($tAll.Elapsed.TotalSeconds, 1)
    Workers = $Workers
    DecompiledOk = $totOk
    DecompiledFail = $totFail
    HitsHeadlessOr9D0 = ($all9d0 | Sort-Object -Unique)
    HitsOwner = ($allOwn | Sort-Object -Unique)
  }
  $summary | ConvertTo-Json -Depth 4 | Set-Content "$outDir\net_master_index.json" -Encoding UTF8
  Write-Host ("[DONE] Wall={0}s | Decompiled={1} (fail={2}) | Headless/9D0 hits={3}" -f $summary.TotalWallSec, $totOk, $totFail, $summary.HitsHeadlessOr9D0.Count)
} finally {
  Remove-Item $poolDir -Recurse -Force -ErrorAction SilentlyContinue
}