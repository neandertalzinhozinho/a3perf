$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/autotest_heavy_collection.ps1"
. "$PSScriptRoot/autotest_heavy_metrics.ps1"

function Assert-Equal($Actual, $Expected, [string]$Description) {
    if ($Actual -ne $Expected) { throw "${Description}: esperado '$Expected', recebido '$Actual'" }
}

$rpt = [IO.Path]::GetTempFileName()
$json = [IO.Path]::GetTempFileName()
try {
    $start = [datetime]::new(2026, 12, 13, 23, 59, 59, 500, [DateTimeKind]::Utc)
    $end = $start.AddSeconds(1)
    $shortBatch = (@('10.000') * 45) -join ','
    $longBatch = (@('10.000') * 39 + @('20.000') * 5 + @('50.000')) -join ','
    $first = "23:59:59 `"A3PERF_HEAVY_FRAMES: start=2026,12,13,23,59,59,550 end=2026,12,14,0,0,0,0 ms=$shortBatch`""
    $second = "0:00:00 A3PERF_HEAVY_FRAMES: start=2026,12,14,0,0,0,0 end=2026,12,14,0,0,0,450 ms=$longBatch"
    @(
        '23:59:59 A3PERF_HEAVY_FRAMES: start=2026,12,13,23,59,59,499 end=2026,12,13,23,59,59,550 ms=999.000'
        '23:59:59 A3PERF_HEAVY_FRAMES: start=2026,12,13,23,59,59,510 end=2026,12,13,23,59,59,540 ms=999.000,0.000'
        $first
        $first
        $second
        '0:00:00 A3PERF_HEAVY_FRAMES: start=2026,12,14,0,0,0,450 end=2026,12,14,0,0,0,501 ms=999.000'
    ) | Set-Content -LiteralPath $rpt -Encoding UTF8
    $frames = Read-HeavyFrameWindow -Path $rpt -WindowStart $start -WindowEnd $end
    Assert-Equal $frames.FrameSamples 90 'lotes completos sem duplicados'
    Assert-Equal $frames.P95Ms 20 'p95 pelo rank superior'
    Assert-Equal $frames.CoverageRatio 0.9 'cobertura limitada pelo relogio'
    $empty = Read-HeavyFrameWindow -Path $rpt -WindowStart $end -WindowEnd $end.AddSeconds(1)
    Assert-Equal $empty.P95Ms $null 'p95 ausente quando nao houver amostras'
    Assert-Equal $empty.CoverageRatio 0 'cobertura quando nao houver amostras'

    $candidate = [pscustomobject]@{
        Label='B'; AvgFps=103; Ticks=2; CoverageRatio=$frames.CoverageRatio; P95Ms=$frames.P95Ms;
        Crash=$false; Early=$false; TelemetryError=''; DllLog='candidate.log'; CoreReady=$true; RuntimeSamples=2;
        Err=0; Wrn=0; NativeFaultLines=0
    }
    $baseline = [pscustomobject]@{
        Label='A'; AvgFps=100; Ticks=2; CoverageRatio=$frames.CoverageRatio; P95Ms=$frames.P95Ms;
        Crash=$false; Early=$false; TelemetryError=''
    }
    [pscustomobject]@{ Baseline=$baseline; Candidate=$candidate } |
        ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $json -Encoding UTF8
    $pair = Get-Content -Raw -LiteralPath $json | ConvertFrom-Json
    $aggregate = Get-HeavyAbAggregate -Pairs @($pair, $pair, $pair)
    Assert-Equal $aggregate.Passed $true 'JSON consumido pelo agregador'
    Assert-Equal $aggregate.CandidateMeanP95Ms 20 'p95 numerico mantido no JSON'

    $before = [pscustomobject]@{
        Timestamp=0; Unreadable=1
        Threads=@{
            1=[pscustomobject]@{StartedTicks=10; CpuMs=10}
            2=[pscustomobject]@{StartedTicks=20; CpuMs=0}
        }
    }
    $after = [pscustomobject]@{
        Timestamp=[Diagnostics.Stopwatch]::Frequency; Unreadable=0
        Threads=@{
            1=[pscustomobject]@{StartedTicks=10; CpuMs=260}
            2=[pscustomobject]@{StartedTicks=21; CpuMs=500}
            3=[pscustomobject]@{StartedTicks=31; CpuMs=10}
        }
    }
    $usage = Get-HeavyThreadCpuUsage -Start $before -End $after
    Assert-Equal $usage.Threads.Count 1 'threads presentes em ambos os limites sem TID reutilizado'
    Assert-Equal $usage.Threads[0].CpuPct 25 'CPU de uma thread em uma CPU logica'
    Assert-Equal $usage.StartUnreadable 1 'contagem de threads inacessiveis'
    $logDir = New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid()))
    $log = Join-Path $logDir.FullName 'a3perf_77.log'
    try {
        Set-Content $log 'ThreadRedistributor v6: Main Thread TID=2'
        Assert-Equal (Get-HeavyPresentCpu $log $usage 77).Status 'NoStableThread' 'TID reutilizado'
        Assert-Equal (Get-HeavyPresentCpu $log $usage 78).Status 'PidMismatch' 'outro PID'
        Add-Content $log 'ThreadRedistributor v6: Main Thread TID=1'
        Assert-Equal (Get-HeavyPresentCpu $log $usage 77).Status 'MultiplePresentTids' 'mudanca de Present'
        Set-Content $log 'ThreadRedistributor v6: Main Thread TID=1'
        $usage.Threads = @([pscustomobject]@{ThreadId=5;CpuPct=99;CpuMs=990}) + $usage.Threads
        Assert-Equal (Get-HeavyPresentCpu $log $usage 77).CpuPct 25 'Present fora do topo'
        $usage.Threads[1].CpuPct = 0
        Assert-Equal (Get-HeavyPresentCpu $log $usage 77).CpuPct 0 'Present ocioso'
    } finally {
        Remove-Item -LiteralPath $log
        $logDir.Delete()
    }
    Write-Host 'PASS reutilizacao/TID, cobertura, p95 e JSON A/B'
} finally {
    Remove-Item -LiteralPath $rpt, $json
}
