$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/autotest_heavy_metrics.ps1"

function Assert-Equal($Actual, $Expected, [string]$Case) {
    if ($Actual -ne $Expected) { throw "$Case (esperado '$Expected', obtido '$Actual')" }
}

$temp = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid())
$null = New-Item -ItemType Directory -Path $temp
$rpt = Join-Path $temp 'arma.rpt'
$dll = Join-Path $temp 'a3perf.log'
$report = Join-Path $temp 'ab.txt'
try {
    $marker = '[INF][RV4Hooks] EXP-1 quarantined: native sensor order'
    $sample = '[INF][Telemetry] [Intercept:ClientSP] FPS=17.0 FrameAvg=58.82ms'
    [IO.File]::WriteAllLines($dll, [string[]]@($marker,$sample))
    Assert-Equal (Test-HeavyQuarantineEvidence (Read-HeavyDllTelemetry $dll)) $true 'quarentena ativa'
    foreach ($bad in @('[INF][UsensNative12T] calls=1','[INF][UsensSchedule] calls=1','[WRN] EXP-1 fault diag:')) {
        [IO.File]::WriteAllLines($dll, [string[]]@($marker,$sample,$bad))
        Assert-Equal (Test-HeavyQuarantineEvidence (Read-HeavyDllTelemetry $dll)) $false 'atividade experimental'
    }
    [IO.File]::WriteAllText($dll,$marker)
    Assert-Equal (Test-HeavyQuarantineEvidence (Read-HeavyDllTelemetry $dll)) $false 'marcador sem amostras'
    $before = "13:00:01 `"A3PERF_HEAVY_TICK: time=10 fps=99 fpsMin=98 units=434`"`r`n13:00:15 `""
    $window = "A3PERF_HEAVY_TICK: time=25 fps=80 fpsMin=79 units=434`"`r`n" +
        "13:00:25 `"A3PERF_HEAVY_TICK: time=35 fps=12 fpsMin=8 units=434`"`r`n" +
        "13:00:35 A3PERF_HEAVY_TICK: time=45 fps=16 fpsMin=12`n" +
        '13:00:45 "A3PERF_HEAVY_TICK: time=55 fps=90 fpsMin=88 units=434"'
    [IO.File]::WriteAllText($rpt, "$before$window`r`n")
    $endOffset = $before.Length + $window.Length
    $metrics = Read-HeavyRptWindow -Path $rpt -StartOffset $before.Length -EndOffset $endOffset
    Assert-Equal $metrics.Ticks 2 'ticks completos'
    Assert-Equal $metrics.AvgFps 14 'FPS medio sem aquecimento ou encerramento'
    Assert-Equal $metrics.AvgMinFps 10 'media de fpsMin'
    $empty = Read-HeavyRptWindow -Path $rpt -StartOffset $endOffset -EndOffset $endOffset
    Assert-Equal $empty.Ticks 0 'janela vazia'
    Assert-Equal $empty.AvgFps $null 'FPS indisponivel'
    $byteAtLineStart = $before.IndexOf("`n") + 1
    $aligned = Read-HeavyRptWindow -Path $rpt -StartOffset $byteAtLineStart -EndOffset $endOffset
    Assert-Equal $aligned.Ticks 3 'primeira linha alinhada'

    [IO.File]::WriteAllLines($rpt, @(
        '23:59:45 "A3PERF_HEAVY_TICK: time=15 fps=99 fpsMin=98 units=434"'
        '23:59:55 "A3PERF_HEAVY_TICK: time=25 fps=80 fpsMin=79 units=434"'
        '00:00:05 "A3PERF_HEAVY_TICK: time=35 fps=12 fpsMin=8 units=434"'
        '00:00:15 "A3PERF_HEAVY_TICK: time=45 fps=16 fpsMin=12 units=432"'
        '00:00:25 "A3PERF_HEAVY_TICK: time=55 fps=90 fpsMin=88 units=434"'
    ))
    $timed = Read-HeavyTimedRptWindow $rpt '2026-12-12T23:59:30' '2026-12-12T23:59:55.100' '2026-12-13T00:00:25.900'
    Assert-Equal $timed.Ticks 2 'virada de dia e segundos parciais nas fronteiras'
    Assert-Equal $timed.AvgFps 14 'FPS selecionado pelo horario, inclusive linhas gravadas depois do fim'
    Assert-Equal $timed.FirstMissionSecond 35 'primeiro segundo da missao'
    Assert-Equal $timed.LastMissionSecond 45 'ultimo segundo da missao'
    Assert-Equal ($timed.UnitsObserved -join ',') '432,434' 'unidades observadas'
    $single = Read-HeavyTimedRptWindow $rpt '2026-12-12T23:59:30' '2026-12-13T00:00:05' '2026-12-13T00:00:15'
    Assert-Equal $single.Ticks 1 'janela inicia exatamente no segundo do tick'

    [IO.File]::WriteAllLines($dll, @(
        '[INF][UsensNative12T] calls=1 ran=0/84 max_u=0.00ms faults=84'
        '[INF][UsensNative12T] calls=40 ran=0/84 max_u=0.00ms faults=0'
        '[INF][UsensNative12T] calls=80 ran=0/84 max_u=1.25ms faults=0'
        '[INF][UsensNative12T] calls=120 ran=10/84 max_u=0.50ms faults=0'
        '[ERR] telemetry error'
    ))
    $telemetry = Read-HeavyDllTelemetry -Path $dll
    Assert-Equal $telemetry.MaxUnitMs 1.25 'maior max_u'
    Assert-Equal $telemetry.MaxUnitWindows 2 'janelas com max_u observado'
    Assert-Equal $telemetry.NativeFaultLines 1 'falhas de uSens'
    Assert-Equal $telemetry.Errors 1 'erros da DLL'
    Assert-Equal $telemetry.CoreReady $false 'inicio do core ausente'
    Assert-Equal $telemetry.RuntimeSamples 1 'amostras efetivas de uSens'
    [IO.File]::WriteAllText($dll, '[INF][Core] a3perf core ready')
    $legacy = Read-HeavyDllTelemetry -Path $dll
    Assert-Equal $legacy.MaxUnitMs $null 'telemetria de versoes sem max_u'
    Assert-Equal $legacy.CoreReady $true 'inicio do core registrado'
    Assert-Equal $legacy.RuntimeSamples 0 'inicio do core sozinho nao comprova execucao'
    [IO.File]::AppendAllText($dll, "`n[INF][FrameBudget] Total=0.75ms | Workers=0(+0)")
    $runtime = Read-HeavyDllTelemetry -Path $dll
    Assert-Equal $runtime.RuntimeSamples 1 'amostra efetiva de FrameBudget'

    $a = [pscustomobject]@{ Label = 'A'; Ticks = 2; AvgFps = 14; Early = $false }
    $b = [pscustomobject]@{
        Label = 'B'; Ticks = 2; AvgFps = 15; DllLog = $dll; NativeFaultLines = 0; TelemetryError = ''
        CoreReady = $true; RuntimeSamples = $runtime.RuntimeSamples
    }
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 0 'A/B com evidencias'
    $b.RuntimeSamples = $legacy.RuntimeSamples
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'B com log apenas de inicializacao'
    $b.RuntimeSamples = $runtime.RuntimeSamples
    $a.Ticks = 1
    Assert-Equal @(Get-HeavyAbFailures $a $b -MinimumTicks 2).Count 1 'uma amostra em A nao comprova a janela de 60 s'
    $a.Ticks = 0
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'A sem amostras'
    $a.Ticks = 2
    $a.Early = $true
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'A interrompido'
    $a.Early = $false
    $b.Ticks = 0
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'B sem amostras'
    $b.Ticks = 2
    $b.NativeFaultLines = $telemetry.NativeFaultLines
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'B com falha de uSens'
    $b.NativeFaultLines = 0
    $b.TelemetryError = 'log vazio'
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'B com log ilegivel'
    $b.TelemetryError = ''
    $b.DllLog = $null
    Assert-Equal @(Get-HeavyAbFailures $a $b).Count 1 'B sem log'

    function New-AggregatePair {
        [pscustomobject]@{
            Baseline = [pscustomobject]@{ Label='A'; Ticks=6; AvgFps=10; CoverageRatio=0.85; Crash=$false; Early=$false; TelemetryError='' }
            Candidate = [pscustomobject]@{ Label='B'; Ticks=6; AvgFps=13; CoverageRatio=0.85; Crash=$false; Early=$false; TelemetryError=''; DllLog='evidence.log'; CoreReady=$true; RuntimeSamples=6; Err=0; Wrn=0; NativeFaultLines=0 }
        }
    }
    $pairs = @(New-AggregatePair; New-AggregatePair; New-AggregatePair)
    $aggregate = Get-HeavyAbAggregate -Pairs $pairs
    Assert-Equal $aggregate.Passed $true 'tres pares com ganho de 3 FPS'
    Assert-Equal $aggregate.ValidPairs 3 'contagem de pares validos'
    # Windows PowerShell 5.1 already returns the JSON array as one object.
    $jsonPairs = $pairs | ConvertTo-Json -Depth 5 | ConvertFrom-Json
    Assert-Equal $jsonPairs.Count 3 'JSON preserva todos os pares'
    Assert-Equal (Get-HeavyAbAggregate -Pairs $jsonPairs).Passed $true 'entrada JSON com PSCustomObjects'
    $jsonPairs[0] | Add-Member SensorMode Quarantine
    Assert-Equal (Get-HeavyAbAggregate -Pairs $jsonPairs).Passed $false 'quarentena nao promove 12T'
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs[0..1]).Passed $false 'dois pares nao promovem'
    $pairs[0].Candidate.Wrn = 1
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'aviso reprova agregado'
    Assert-Equal @(Get-HeavyAbFailures $pairs[0].Baseline $pairs[0].Candidate).Count 1 'aviso reprova par'
    $pairs[0].Candidate.Wrn = 0
    $pairs[0].Baseline.CoverageRatio = 0.79
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'cobertura baixa'
    $pairs[0].Baseline.CoverageRatio = $null
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'cobertura ausente'
    $pairs[0].Baseline.CoverageRatio = [double]::NaN
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'cobertura NaN'
    $pairs[0].Baseline.CoverageRatio = 0.85
    foreach ($pair in $pairs) { $pair.Candidate.AvgFps = 12.99 }
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'ganho abaixo do limiar sem p95'
    foreach ($pair in $pairs) {
        $pair.Baseline | Add-Member P95Ms 100
        $pair.Candidate | Add-Member P95Ms 95
    }
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $true 'reducao exata de 5 por cento p95'
    $pairs[0].Candidate.P95Ms = $null
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'p95 incompleto nao promove'
    $pairs[0].Candidate.P95Ms = 95
    $pairs[0].Candidate.Crash = $true
    $fourPairs = @($pairs) + @(New-AggregatePair)
    $invalidIncluded = Get-HeavyAbAggregate -Pairs $fourPairs
    Assert-Equal $invalidIncluded.ValidPairs 3 'tres pares validos com quarto invalido'
    Assert-Equal $invalidIncluded.Passed $false 'nao descarta silenciosamente par invalido'
    $pairs[0].Candidate.Crash = $false
    $pairs[0].Candidate.AvgFps = [double]::PositiveInfinity
    Assert-Equal (Get-HeavyAbAggregate -Pairs $pairs).Passed $false 'FPS infinito'
    Assert-Equal (Get-HeavyAbAggregate -Pairs @([pscustomobject]@{Baseline=$null;Candidate=$null})).Passed $false 'par malformado'

    $occurredAt = [datetime]'2026-12-13T00:00:26'
    Write-HeavyAbRunFailure -Path $report -Label 'A_VANILLA' -Reason 'morreu no boot (exit=7)' -OccurredAt $occurredAt | Out-Null
    $failureReport = (Get-Content -LiteralPath $report -Raw).Trim()
    Assert-Equal $failureReport '[2026-12-13T00:00:26.0000000] FAIL [A_VANILLA] morreu no boot (exit=7)' 'registro persistido sem RPT'
    Write-Host 'PASS: metricas A/B offline'
} finally {
    Remove-Item -LiteralPath $rpt, $dll, $report -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $temp
}
