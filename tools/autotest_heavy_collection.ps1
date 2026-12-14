function ConvertFrom-HeavyFrameClock {
    param([string]$Clock)

    $parts = $Clock.Split(',')
    [datetime]::new(
        [int]$parts[0], [int]$parts[1], [int]$parts[2],
        [int]$parts[3], [int]$parts[4], [int]$parts[5], [int]$parts[6],
        [DateTimeKind]::Utc
    )
}

function Read-HeavyFrameWindow {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][datetime]$WindowStart,
        [Parameter(Mandatory)][datetime]$WindowEnd
    )

    $start = $WindowStart.ToUniversalTime()
    $end = $WindowEnd.ToUniversalTime()
    if ($end -le $start) { throw "Janela de frames invalida ($Path)" }

    $invariant = [Globalization.CultureInfo]::InvariantCulture
    $clockPattern = '\d{4}(?:,\d{1,3}){6}'
    $framePattern = '\d{1,9}\.\d{3}'
    $batchPattern = "^\s*(?:\d{1,2}:\d{2}:\d{2}\s+)?`"?A3PERF_HEAVY_FRAMES: start=($clockPattern) end=($clockPattern) ms=($framePattern(?:,$framePattern){0,63})`"?\s*$"
    $samples = [Collections.Generic.List[double]]::new()
    $lastBatchEnd = $start
    $coveredMs = 0.0
    foreach ($line in [IO.File]::ReadLines($Path)) {
        if ($line -notmatch $batchPattern) { continue }
        try {
            $batchStart = ConvertFrom-HeavyFrameClock $Matches[1]
            $batchEnd = ConvertFrom-HeavyFrameClock $Matches[2]
        } catch {
            continue
        }
        # Both boundaries were captured next to the frame callbacks at millisecond resolution.
        # Keep complete batches inside the host window and prevent counting overlaps or duplicates.
        if ($batchStart -lt $lastBatchEnd -or $batchStart -lt $start -or $batchEnd.AddMilliseconds(1) -gt $end -or $batchEnd -le $batchStart) { continue }
        $values = $Matches[3].Split(',')
        $batch = [Collections.Generic.List[double]]::new()
        $sampleMs = 0.0
        foreach ($value in $values) {
            $ms = [double]::Parse($value, $invariant)
            if ($ms -le 0) { break }
            $batch.Add($ms)
            $sampleMs += $ms
        }
        if ($batch.Count -ne $values.Count) { continue }
        $samples.AddRange($batch)
        # The sum of the engine deltas and the observed span both bound the covered time.
        $coveredMs += [math]::Min($sampleMs, ($batchEnd - $batchStart).TotalMilliseconds)
        $lastBatchEnd = $batchEnd
    }
    $p95 = $null
    if ($samples.Count) {
        $samples.Sort()
        $p95 = $samples[([int][math]::Ceiling(0.95 * $samples.Count) - 1)]
    }
    [pscustomobject]@{
        FrameSamples = $samples.Count
        P95Ms = $p95
        CoverageRatio = $coveredMs / ($end - $start).TotalMilliseconds
    }
}

function Get-HeavyThreadCpuSnapshot {
    param([Parameter(Mandatory)][Diagnostics.Process]$Process)

    $Process.Refresh()
    $threads = @{}
    $unreadable = 0
    $timestamp = [Diagnostics.Stopwatch]::GetTimestamp()
    foreach ($thread in $Process.Threads) {
        try {
            # Include creation time to guard against Windows reusing a thread ID.
            $threads[$thread.Id] = [pscustomobject]@{
                StartedTicks = $thread.StartTime.ToUniversalTime().Ticks
                CpuMs = $thread.TotalProcessorTime.TotalMilliseconds
            }
        } catch {
            $unreadable++
        }
    }
    [pscustomobject]@{ Threads = $threads; Unreadable = $unreadable; Timestamp = $timestamp }
}

function Get-HeavyThreadCpuUsage {
    param(
        [Parameter(Mandatory)]$Start,
        [Parameter(Mandatory)]$End
    )

    $wallMs = ($End.Timestamp - $Start.Timestamp) * 1000.0 / [Diagnostics.Stopwatch]::Frequency
    if ($wallMs -le 0) { throw 'Janela de CPU por thread invalida' }
    $usage = foreach ($id in $Start.Threads.Keys) {
        $before = $Start.Threads[$id]
        $after = $End.Threads[$id]
        if ($null -eq $after -or $before.StartedTicks -ne $after.StartedTicks -or $after.CpuMs -lt $before.CpuMs) { continue }
        $usedMs = $after.CpuMs - $before.CpuMs
        [pscustomobject]@{
            ThreadId = $id
            CpuMs = $usedMs
            CpuPct = [math]::Round($usedMs * 100 / $wallMs, 2)
        }
    }
    [pscustomobject]@{
        WallMs = $wallMs
        StartThreads = $Start.Threads.Count
        EndThreads = $End.Threads.Count
        StartUnreadable = $Start.Unreadable
        EndUnreadable = $End.Unreadable
        Threads = @($usage | Sort-Object -Property @{ Expression = 'CpuMs'; Descending = $true }, 'ThreadId')
    }
}

# Match only the PID-specific redistributor log to stable thread deltas.
# CPU time excludes off-CPU intervals. The remainder is not a wait measurement.
function Get-HeavyPresentCpu {
    param([string]$DllLog, $ThreadCpu, [int]$ProcessId)
    $out = [pscustomobject]@{Status='Unavailable'; ThreadId=$null; CpuMs=$null; CpuPct=$null}
    if (!$DllLog -or !$ThreadCpu -or $ProcessId -le 0) { return $out }
    if ([IO.Path]::GetFileName($DllLog) -ne "a3perf_${ProcessId}.log") {
        $out.Status='PidMismatch'
        return $out
    }
    if (!(Test-Path -LiteralPath $DllLog -PathType Leaf)) { return $out }
    $ids = @(Select-String -LiteralPath $DllLog -Pattern 'ThreadRedistributor v\d+: Main Thread TID=([1-9]\d*)\b' |
        ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
    if (!$ids.Count) { return $out }
    if ($ids.Count -ne 1) { $out.Status='MultiplePresentTids'; return $out }
    $out.ThreadId = $ids[0]
    $rows = @($ThreadCpu.Threads | Where-Object ThreadId -eq $out.ThreadId)
    if ($rows.Count -ne 1) { $out.Status='NoStableThread'; return $out }
    $out.Status='Matched'
    $out.CpuMs=$rows[0].CpuMs
    $out.CpuPct=$rows[0].CpuPct
    return $out
}
