function Get-HeavyTickSummary {
    param([object[]]$Samples)

    [pscustomobject]@{
        Ticks = $Samples.Count
        AvgFps = $(if ($Samples.Count) { [math]::Round(($Samples | Measure-Object Fps -Average).Average, 2) } else { $null })
        AvgMinFps = $(if ($Samples.Count) { [math]::Round(($Samples | Measure-Object FpsMin -Average).Average, 2) } else { $null })
        FirstMissionSecond = $(if ($Samples.Count) { $Samples[0].Time } else { $null })
        LastMissionSecond = $(if ($Samples.Count) { $Samples[-1].Time } else { $null })
        UnitsObserved = @($Samples | ForEach-Object Units | Where-Object { $null -ne $_ } | Sort-Object -Unique)
    }
}

function Read-HeavyTimedRptWindow {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][datetime]$RptStarted,
        [Parameter(Mandatory)][datetime]$WindowStart,
        [Parameter(Mandatory)][datetime]$WindowEnd
    )

    if ($WindowEnd -le $WindowStart -or $WindowStart -lt $RptStarted) {
        throw "Janela de horario invalida para o RPT ($Path)"
    }
    $day = $RptStarted.Date
    $previousClock = $RptStarted.TimeOfDay
    $samples = @(foreach ($line in [IO.File]::ReadLines($Path)) {
        if ($line -notmatch '^\s*(\d{1,2}:\d{2}:\d{2})\s+"?A3PERF_HEAVY_TICK: time=(\d+) fps=(\d+) fpsMin=(\d+)(?: units=(\d+))?"?\s*$') {
            continue
        }
        $tickClock = [timespan]::Parse($Matches[1], [Globalization.CultureInfo]::InvariantCulture)
        # Small backward jumps can occur in a local clock. A large jump marks midnight.
        if (($previousClock - $tickClock).TotalHours -gt 12) { $day = $day.AddDays(1) }
        $previousClock = $tickClock
        $timestamp = $day + $tickClock
        # Include a tick only when its entire logged second is within the measurement window.
        if ($timestamp -ge $WindowStart -and $timestamp.AddSeconds(1) -le $WindowEnd) {
            [pscustomobject]@{
                Time = [long]$Matches[2]
                Fps = [long]$Matches[3]
                FpsMin = [long]$Matches[4]
                Units = $(if ($Matches.ContainsKey(5)) { [long]$Matches[5] } else { $null })
            }
        }
    })
    Get-HeavyTickSummary -Samples $samples
}

function Read-HeavyRptWindow {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][long]$StartOffset,
        [Parameter(Mandatory)][long]$EndOffset
    )

    $stream = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try {
        $length = $EndOffset - $StartOffset
        if ($StartOffset -lt 0 -or $length -lt 0 -or $length -gt [int]::MaxValue -or $EndOffset -gt $stream.Length) {
            throw "Janela RPT invalida: $StartOffset..$EndOffset ($Path)"
        }
        $startsOnLine = $StartOffset -eq 0
        if (-not $startsOnLine) {
            $stream.Position = $StartOffset - 1
            $startsOnLine = $stream.ReadByte() -eq 10
        }
        $stream.Position = $StartOffset
        $reader = [IO.BinaryReader]::new($stream)
        $bytes = $reader.ReadBytes([int]$length)
        if ($bytes.Length -ne $length) { throw "RPT truncado durante leitura ($Path)" }
    } finally {
        $stream.Dispose()
    }

    # The tick marker and its values are ASCII in Arma's RPT.
    $lines = [Text.Encoding]::ASCII.GetString($bytes).Split("`n")
    $firstLine = if ($startsOnLine) { 0 } else { 1 }
    $ticks = @(for ($i = $firstLine; $i -lt $lines.Count - 1; $i++) {
        if ($lines[$i] -match 'A3PERF_HEAVY_TICK: time=(\d+) fps=(\d+) fpsMin=(\d+)(?: units=(\d+))?"?\s*$') {
            [pscustomobject]@{
                Time = [long]$Matches[1]
                Fps = [long]$Matches[2]
                FpsMin = [long]$Matches[3]
                Units = $(if ($Matches.ContainsKey(4)) { [long]$Matches[4] } else { $null })
            }
        }
    })

    Get-HeavyTickSummary -Samples $ticks
}

function Read-HeavyDllTelemetry {
    param([Parameter(Mandatory)][string]$Path)

    $text = Get-Content -LiteralPath $Path -Raw -ErrorAction Stop
    if ([string]::IsNullOrWhiteSpace($text)) { throw "Log da DLL vazio ($Path)" }
    $lines = $text -split '\r?\n'
    $nativeLines = @($lines | Where-Object { $_ -match '\[UsensNative12T\]' })
    $invariant = [Globalization.CultureInfo]::InvariantCulture
    $values = @(foreach ($line in $nativeLines) {
        # A later ran=0 can be a truncated average. Retain it only if a positive maximum proves a sample exists.
        $reportedNoRuns = $line -match '\bran=0/'
        if ($line -match '\bmax_u=(\d+(?:\.\d+)?)ms\b') {
            $value = [double]::Parse($Matches[1], $invariant)
            if (-not $reportedNoRuns -or $value -gt 0) { $value }
        }
    })
    $faultLines = @($lines | Where-Object { $_ -match '\[UsensNative12T\].*\bfaults=[1-9]\d*\b|EXP-1 fault diag:' })
    $quarantined = $text -match '\[RV4Hooks\] EXP-1 quarantined: native sensor order\b'
    $runtimeSamples = @($lines | Where-Object {
        $_ -match '\[FrameBudget\] Total=(?:[1-9]\d*(?:\.\d+)?|0\.\d*[1-9]\d*)ms\b' -or
        $_ -match '\[UsensNative12T\].*\bcalls=[1-9]\d*\s+ran=[1-9]\d*/[1-9]\d*\b'
    })

    [pscustomobject]@{
        UsensQuarantined = $quarantined
        QuarantineSamples = @($lines | Where-Object {
            $_ -match '\[Telemetry\] \[Intercept:ClientSP\] FPS=[1-9]\d*(?:\.\d+)? FrameAvg=[1-9]\d*(?:\.\d+)?ms'
        }).Count
        ExperimentalActivity = $text -match '\[UsensNative12T\]|\[UsensSchedule\]|EXP-1 diag: (captura inicial|primeiro submit)|EXP-1 fault diag:'
        CoreReady = $text -match '\[Core\] a3perf core ready\b'
        RuntimeSamples = $runtimeSamples.Count
        Errors = [regex]::Matches($text, '\[ERR\]').Count
        Warnings = [regex]::Matches($text, '\[WRN\]').Count
        NativeFaultLines = $faultLines.Count
        MaxUnitMs = $(if ($values.Count) { ($values | Measure-Object -Maximum).Maximum } else { $null })
        MaxUnitWindows = $values.Count
        VisLines = @($lines | Where-Object { $_ -match 'VisParChunk|jobVisPar' })
        FbLines = @($lines | Where-Object { $_ -match 'FrameBudget' } | Select-Object -Last 6)
        HookLines = @($lines | Where-Object { $_ -match 'RV4Hooks|Hook ' } | Select-Object -First 20)
    }
}

function Test-HeavyQuarantineEvidence($Telemetry) {
    return ($Telemetry.UsensQuarantined -and $Telemetry.QuarantineSamples -gt 0 -and
        -not $Telemetry.ExperimentalActivity -and $Telemetry.NativeFaultLines -eq 0)
}

function Get-HeavyAbFailures {
    param($Baseline, $Candidate, [int]$MinimumTicks = 1)

    foreach ($run in @($Baseline, $Candidate)) {
        if ($run.Crash -or $run.Early) { "$($run.Label): interrupcao ou crash" }
        if ($run.TelemetryError) { "$($run.Label): $($run.TelemetryError)" }
        if ($run.Ticks -lt $MinimumTicks -or $run.AvgFps -le 0) {
            "$($run.Label): amostras FPS insuficientes ou invalidas na janela (minimo $MinimumTicks)"
        }
    }
    if (-not $Candidate.DllLog) { "$($Candidate.Label): log da DLL ausente" }
    elseif (-not $Candidate.TelemetryError -and (-not $Candidate.CoreReady -or $Candidate.RuntimeSamples -lt 1)) {
        "$($Candidate.Label): log da DLL sem inicio do core ou metricas de execucao"
    }
    if ($Candidate.Err -gt 0 -or $Candidate.NativeFaultLines -gt 0) { "$($Candidate.Label): falhas no log da DLL" }
    if ($Candidate.Wrn -gt 0) { "$($Candidate.Label): avisos no log da DLL" }
}

function Get-HeavyAbAggregate {
    <#
    Each pair has Baseline and Candidate run objects (the Run-One schema).
    CoverageRatio is the observed wall-clock sample span / measured wall duration,
    supplied by the collector, never inferred from mission time or tick count.
    Optional P95Ms must come from frame-time samples, never diag_fpsMin.
    Averages below weight each repeated run equally; MeanP95Ms is NOT a pooled p95.
    All supplied pairs must be valid: invalid runs cannot be silently discarded.
    #>
    param(
        [Parameter(Mandatory)][object[]]$Pairs,
        [ValidateRange(3, 2147483647)][int]$MinimumPairs = 3,
        [ValidateRange(0.0, 1.0)][double]$MinimumCoverage = 0.8
    )
    $failures = [Collections.Generic.List[string]]::new()
    $valid = [Collections.Generic.List[object]]::new()
    $index = 0
    foreach ($pair in $Pairs) {
        $index++
        $before = $failures.Count
        if ($pair.SensorMode -eq 'Quarantine') {
            $failures.Add("Par ${index}: diagnostico isolado nao valida o modo 12T")
        }
        if ($null -eq $pair.Baseline -or $null -eq $pair.Candidate) {
            $failures.Add("Par ${index}: Baseline/Candidate ausente")
            continue
        }
        foreach ($reason in @(Get-HeavyAbFailures $pair.Baseline $pair.Candidate -MinimumTicks 2)) {
            $failures.Add("Par ${index}: $reason")
        }
        foreach ($run in @($pair.Baseline, $pair.Candidate)) {
            foreach ($field in @('AvgFps', 'CoverageRatio')) {
                $number = 0.0
                $value = $run.$field
                if ($null -eq $value -or -not [double]::TryParse([string]$value, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$number) -or
                    [double]::IsNaN($number) -or [double]::IsInfinity($number) -or
                    ($field -eq 'AvgFps' -and $number -le 0) -or
                    ($field -eq 'CoverageRatio' -and ($number -lt $MinimumCoverage -or $number -gt 1))) {
                    $failures.Add("Par ${index}: $($run.Label) $field ausente, invalido ou insuficiente")
                }
            }
        }
        if ($before -eq $failures.Count) { $valid.Add($pair) }
    }
    if ($valid.Count -lt $MinimumPairs) { $failures.Add("Pares validos insuficientes: $($valid.Count)/$MinimumPairs") }
    $avgA = $null; $avgB = $null; $delta = $null; $p95A = $null; $p95B = $null; $reduction = $null
    if ($valid.Count) {
        $avgA = ($valid | ForEach-Object { [double]$_.Baseline.AvgFps } | Measure-Object -Average).Average
        $avgB = ($valid | ForEach-Object { [double]$_.Candidate.AvgFps } | Measure-Object -Average).Average
        $delta = $avgB - $avgA
        $p95Complete = $true
        foreach ($pair in $valid) {
            foreach ($run in @($pair.Baseline, $pair.Candidate)) {
                $number = 0.0
                if ($null -eq $run.P95Ms -or -not [double]::TryParse([string]$run.P95Ms, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$number) -or
                    [double]::IsNaN($number) -or [double]::IsInfinity($number) -or $number -le 0) { $p95Complete = $false }
            }
        }
        if ($p95Complete) {
            $p95A = ($valid | ForEach-Object { [double]$_.Baseline.P95Ms } | Measure-Object -Average).Average
            $p95B = ($valid | ForEach-Object { [double]$_.Candidate.P95Ms } | Measure-Object -Average).Average
            $reduction = 100 * ($p95A - $p95B) / $p95A
        }
        if ($delta -lt 3 -and ($null -eq $reduction -or $reduction -lt 5)) {
            $failures.Add('Ganho insuficiente: exige >=3 FPS ou >=5% de reducao na media dos p95 por rodada')
        }
    }
    [pscustomobject]@{
        Passed = $failures.Count -eq 0
        ValidPairs = $valid.Count
        TotalPairs = $Pairs.Count
        BaselineAvgFps = $avgA
        CandidateAvgFps = $avgB
        DeltaFps = $delta
        BaselineMeanP95Ms = $p95A
        CandidateMeanP95Ms = $p95B
        MeanP95ReductionPercent = $reduction
        Failures = @($failures.ToArray())
    }
}

function Write-HeavyAbRunFailure {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][string]$Label,
        [Parameter(Mandatory)][string]$Reason,
        [Parameter(Mandatory)][datetime]$OccurredAt
    )

    "[$($OccurredAt.ToString('o'))] FAIL [$Label] $Reason" | Tee-Object -FilePath $Path -ErrorAction Stop
}
