param(
    [Parameter(Mandatory=$true)][string]$Video,
    [int]$Seconds = 1830,
    [switch]$Preview,
    [string]$Output = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $projectRoot 'build\Release\LiteWallpaper.exe'
$videoPath = (Resolve-Path -LiteralPath $Video).Path
if ($Seconds -lt 15) { throw 'Use at least 15 seconds.' }
if (Get-Process LiteWallpaper -ErrorAction SilentlyContinue) { throw 'Exit the existing wallpaper process before measuring.' }
if (!$Output) { $Output = Join-Path $projectRoot 'build\measurement.csv' }
$testArgs = '--video "{0}" --smoke-test --duration {1}' -f $videoPath, $Seconds
if ($Preview) { $testArgs += ' --preview' }
$testProcess = Start-Process -FilePath $exe -ArgumentList $testArgs -WindowStyle Hidden -PassThru
$start = [DateTime]::UtcNow
$previousTime = $start
$previousCpu = 0.0
$rows = [System.Collections.Generic.List[object]]::new()
while (!$testProcess.HasExited) {
    Start-Sleep -Seconds 5
    $testProcess.Refresh()
    if ($testProcess.HasExited) { break }
    $now = [DateTime]::UtcNow
    $cpu = $testProcess.TotalProcessorTime.TotalSeconds
    $row = [pscustomobject]@{
        elapsed_s = [Math]::Round(($now - $start).TotalSeconds, 2)
        cpu_percent_total = [Math]::Round(100 * ($cpu - $previousCpu) / ($now - $previousTime).TotalSeconds / [Environment]::ProcessorCount, 3)
        private_mb = [Math]::Round($testProcess.PrivateMemorySize64 / 1MB, 2)
        working_set_mb = [Math]::Round($testProcess.WorkingSet64 / 1MB, 2)
        handles = $testProcess.HandleCount
    }
    $rows.Add($row)
    $row | Export-Csv -LiteralPath $Output -NoTypeInformation -Append -Encoding utf8
    $previousTime = $now
    $previousCpu = $cpu
}
$testProcess.WaitForExit()
[pscustomobject]@{
    exit_code = $testProcess.ExitCode
    samples = $rows.Count
    cpu_mean_percent = ($rows | Measure-Object cpu_percent_total -Average).Average
    private_peak_mb = ($rows | Measure-Object private_mb -Maximum).Maximum
    private_first_mb = if ($rows.Count) { $rows[0].private_mb } else { 0 }
    private_last_mb = if ($rows.Count) { $rows[$rows.Count - 1].private_mb } else { 0 }
} | ConvertTo-Json | Set-Content -LiteralPath ([IO.Path]::ChangeExtension($Output, '.json')) -Encoding utf8
if ($testProcess.ExitCode) { throw "Playback test exited with $($testProcess.ExitCode). See %LOCALAPPDATA%\LiteWallpaper\engine.log." }
