# Per-frame CPU benchmark for the video render path.
# Reports frames rendered, wall time, total CPU seconds and CPU microseconds per frame.
# Run it before and after a change: the number that matters is us/frame (lower is better).
#
#   powershell -ExecutionPolicy Bypass -File scripts\bench.ps1
#   ... -Video <mp4> -Seconds 30 -Repeat 3
#
# Why frames and not CPU%: the render loop is vblank-bound, so CPU% moves with refresh
# rate and machine load. CPU-seconds / frames isolates the per-frame work.
param(
    [string]$Video = '',
    [int]$Seconds = 30,
    [int]$Repeat = 3,
    [switch]$Preview
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $projectRoot 'build\Release\LiteWallpaper.exe'
$logPath = Join-Path $env:LOCALAPPDATA 'LiteWallpaper\engine.log'

if (-not $Video) {
    $first = Get-ChildItem -LiteralPath (Join-Path $projectRoot '.test-media') -Filter *.mp4 -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($first) { $Video = $first.FullName }
}
if (-not $Video -or -not (Test-Path -LiteralPath $Video)) { throw 'No .mp4 found; pass -Video <path>.' }
if (-not (Test-Path -LiteralPath $exe)) { throw "Missing $exe (build first)." }
if (Get-Process LiteWallpaper -ErrorAction SilentlyContinue) {
    throw 'Exit the running LiteWallpaper instance first (it also breaks the build).'
}

$samples = [System.Collections.Generic.List[object]]::new()
for ($run = 1; $run -le $Repeat; ++$run) {
    # Skip whatever is already in the log so we only read this run's lines.
    $skip = 0
    if (Test-Path -LiteralPath $logPath) { $skip = (Get-Content -LiteralPath $logPath).Count }

    # --preview keeps the surface off the desktop; --smoke-test also exercises pause/resume.
    $args = '--video "{0}" --preview --smoke-test --duration {1}' -f $Video, $Seconds
    $proc = Start-Process -FilePath $exe -ArgumentList $args -PassThru
    $clock = [System.Diagnostics.Stopwatch]::StartNew()
    if (-not $proc.WaitForExit(($Seconds + 60) * 1000)) {
        $proc.Kill()
        throw "Run $run timed out."
    }
    $clock.Stop()
    if ($proc.ExitCode) { throw "Run $run exited with $($proc.ExitCode); see $logPath." }

    $tail = @()
    if (Test-Path -LiteralPath $logPath) {
        $tail = Get-Content -LiteralPath $logPath | Select-Object -Skip $skip
    }
    $stopLine = $tail | Select-String -Pattern 'STOP frames=(\d+)' | Select-Object -Last 1
    if (-not $stopLine) { throw "Run $run left no STOP line in $logPath." }
    $frames = [int]$stopLine.Matches[0].Groups[1].Value
    $cpuSeconds = $proc.TotalProcessorTime.TotalSeconds
    $samples.Add([pscustomobject]@{
        run        = $run
        frames     = $frames
        wall_s     = [Math]::Round($clock.Elapsed.TotalSeconds, 2)
        cpu_s      = [Math]::Round($cpuSeconds, 4)
        us_per_frame = [Math]::Round($cpuSeconds * 1e6 / [Math]::Max($frames, 1), 2)
    })
    Write-Host ("run {0}: frames={1} cpu={2:N4}s us/frame={3}" -f $run, $frames, $cpuSeconds,
        [Math]::Round($cpuSeconds * 1e6 / [Math]::Max($frames, 1), 2))
}

$summary = [pscustomobject]@{
    runs          = $Repeat
    frames_mean   = [Math]::Round(($samples | Measure-Object frames -Average).Average, 1)
    us_per_frame_mean = [Math]::Round(($samples | Measure-Object us_per_frame -Average).Average, 2)
    us_per_frame_min  = ($samples | Measure-Object us_per_frame -Minimum).Minimum
    us_per_frame_max  = ($samples | Measure-Object us_per_frame -Maximum).Maximum
}
Write-Host ''
$samples | Format-Table -AutoSize | Out-String | Write-Host
$summary | ConvertTo-Json | Write-Host
