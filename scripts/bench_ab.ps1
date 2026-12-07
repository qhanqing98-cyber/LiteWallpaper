# Interleaved A/B benchmark for the video render path.
#
# Alternates two binaries round by round (A,B then B,A) so CPU frequency drift and
# background load hit both equally. Reports the median CPU microseconds per frame.
#
#   powershell -ExecutionPolicy Bypass -File scripts\bench_ab.ps1 -A a.exe -B b.exe -Rounds 6
#
# Note on measurement: TotalProcessorTime ticks at ~15.6 ms. A 20 s run costs ~0.3 s of
# CPU (about 20 ticks), so a single run is quantised to roughly +/-40 us/frame. Only the
# median over several interleaved rounds is meaningful; ignore single-run differences.
param(
    [Parameter(Mandatory = $true)][string]$A,
    [Parameter(Mandatory = $true)][string]$B,
    [string]$Video = '',
    [int]$Seconds = 20,
    [int]$Rounds = 6
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$logPath = Join-Path $env:LOCALAPPDATA 'LiteWallpaper\engine.log'
if (-not $Video) {
    $first = Get-ChildItem -LiteralPath (Join-Path $projectRoot '.test-media') -Filter *.mp4 -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($first) { $Video = $first.FullName }
}
if (-not (Test-Path -LiteralPath $Video)) { throw 'No .mp4 found; pass -Video <path>.' }
foreach ($exe in @($A, $B)) { if (-not (Test-Path -LiteralPath $exe)) { throw "Missing $exe." } }

function Measure-One([string]$exe) {
    if (Get-Process LiteWallpaper -ErrorAction SilentlyContinue) {
        Get-Process LiteWallpaper | Stop-Process -Force
        Start-Sleep -Milliseconds 400
    }
    $skip = 0
    if (Test-Path -LiteralPath $logPath) { $skip = (Get-Content -LiteralPath $logPath).Count }
    # No --smoke-test here: its deliberate 3 s pause would deflate the frame count.
    $argLine = '--video "{0}" --preview --duration {1}' -f $Video, $Seconds
    $proc = Start-Process -FilePath $exe -ArgumentList $argLine -PassThru
    if (-not $proc.WaitForExit(($Seconds + 60) * 1000)) { $proc.Kill(); throw 'timeout' }
    if ($proc.ExitCode) { throw "exit $($proc.ExitCode)" }
    $tail = Get-Content -LiteralPath $logPath | Select-Object -Skip $skip
    $stopLine = $tail | Select-String -Pattern 'STOP frames=(\d+)' | Select-Object -Last 1
    if (-not $stopLine) { throw 'no STOP line' }
    $frames = [int]$stopLine.Matches[0].Groups[1].Value
    $cpu = $proc.TotalProcessorTime.TotalSeconds
    return [pscustomobject]@{ frames = $frames; cpu_s = $cpu; us_per_frame = $cpu * 1e6 / [Math]::Max($frames, 1) }
}

$rows = [System.Collections.Generic.List[object]]::new()
for ($round = 1; $round -le $Rounds; ++$round) {
    $order = if ($round % 2) { @(@('A', $A), @('B', $B)) } else { @(@('B', $B), @('A', $A)) }
    foreach ($pair in $order) {
        $m = Measure-One $pair[1]
        $rows.Add([pscustomobject]@{ round = $round; variant = $pair[0]; frames = $m.frames
                us_per_frame = [Math]::Round($m.us_per_frame, 2) })
        Write-Host ("round {0} {1}: frames={2} us/frame={3:N2}" -f $round, $pair[0], $m.frames, $m.us_per_frame)
    }
}

function Median($values) {
    $sorted = @($values | Sort-Object)
    $n = $sorted.Count
    if ($n -eq 0) { return 0 }
    if ($n % 2) { return $sorted[[int][Math]::Floor($n / 2)] }
    return ($sorted[$n / 2 - 1] + $sorted[$n / 2]) / 2
}
$aVals = @($rows | Where-Object variant -eq 'A' | ForEach-Object us_per_frame)
$bVals = @($rows | Where-Object variant -eq 'B' | ForEach-Object us_per_frame)
$aMed = Median $aVals
$bMed = Median $bVals
Write-Host ''
$rows | Format-Table -AutoSize | Out-String | Write-Host
[pscustomobject]@{
    a_median_us_per_frame = [Math]::Round($aMed, 2)
    b_median_us_per_frame = [Math]::Round($bMed, 2)
    speedup               = [Math]::Round($aMed / [Math]::Max($bMed, 0.01), 3)
    a_min                 = ($aVals | Measure-Object -Minimum).Minimum
    b_min                 = ($bVals | Measure-Object -Minimum).Minimum
    note                  = 'single-run difference below ~40 us/frame is measurement noise'
} | ConvertTo-Json | Write-Host
