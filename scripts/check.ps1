# One-command verification loop: build + unit tests + whitespace check + smoke test.
# Details: docs/WORKFLOW.md  Rules: AGENTS.md "验证回路"
#
#   powershell -ExecutionPolicy Bypass -File scripts\check.ps1
#   ... -SkipSmoke              build + ctest only
#   ... -Video <path.mp4>       pick the smoke-test clip explicitly
#
# Exit codes: 0 all green, 1 build or tests failed, 2 diff check failed, 3 smoke failed.
# This file is intentionally ASCII-only: Windows PowerShell 5.1 reads UTF-8 without a BOM
# as ANSI, so non-ASCII text here would be mojibake.
param(
    [switch]$SkipSmoke,
    [string]$Video = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $projectRoot 'build\Release\LiteWallpaper.exe'
$engineLog = Join-Path $env:LOCALAPPDATA 'LiteWallpaper\engine.log'
$results = [System.Collections.Generic.List[object]]::new()

function Report([string]$name, [bool]$ok, [string]$detail) {
    $results.Add([pscustomobject]@{
        Step   = $name
        Result = $(if ($ok) { 'PASS' } else { 'FAIL' })
        Detail = $detail
    })
}

# 0) A running instance makes the linker fail with LNK1104 (the exe is locked).
$running = Get-Process -Name LiteWallpaper -ErrorAction SilentlyContinue
if ($running) {
    $running | Stop-Process -Force
    Start-Sleep -Milliseconds 400
    Report 'stop running instance' $true 'was running, stopped before build'
}

# 1) Build + unit tests (CMake, MSVC, ctest).
$buildLog = Join-Path $env:TEMP 'litewallpaper-check-build.log'
& powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1') *> $buildLog
$buildCode = $LASTEXITCODE
$testsPassed = $false
if (Test-Path -LiteralPath $buildLog) {
    $testsPassed = (Select-String -LiteralPath $buildLog -Pattern '100% tests passed' -SimpleMatch -Quiet) -eq $true
}
Report 'build + ctest' ($buildCode -eq 0 -and $testsPassed) "exit=$buildCode tests_passed=$testsPassed"
if ($buildCode -ne 0) {
    Write-Host '--- build log (tail) ---'
    Get-Content -LiteralPath $buildLog | Select-Object -Last 30
}

# 2) Whitespace / conflict-marker check on the pending diff.
#    Git writes "LF will be replaced by CRLF" to stderr; with ErrorActionPreference=Stop that
#    surfaces as a terminating NativeCommandError, so relax it for this one call.
if ((Test-Path -LiteralPath (Join-Path $projectRoot '.git')) -and (Get-Command git -ErrorAction SilentlyContinue)) {
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    Push-Location $projectRoot
    $diffOut = & git diff --check 2>$null
    $diffCode = $LASTEXITCODE
    Pop-Location
    $ErrorActionPreference = $savedPreference
    $detail = $(if ($diffOut) { ($diffOut | Select-Object -First 3) -join ' | ' } else { 'clean' })
    Report 'git diff --check' ($diffCode -eq 0) $detail
}

# 3) Smoke test: render -> pause -> resume in 14 s, exit code 0 and "SMOKE PASS" in the log.
if (-not $SkipSmoke) {
    if (-not $Video) {
        $mediaDir = Join-Path $projectRoot '.test-media'
        $firstClip = Get-ChildItem -LiteralPath $mediaDir -Filter *.mp4 -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($firstClip) { $Video = $firstClip.FullName }
    }
    if (-not $Video -or -not (Test-Path -LiteralPath $Video)) {
        Report 'smoke' $true 'SKIPPED: no .mp4 found, pass -Video <path> to enable'
    } elseif (-not (Test-Path -LiteralPath $exe)) {
        Report 'smoke' $false "missing $exe (build first)"
    } else {
        $skipLines = 0
        if (Test-Path -LiteralPath $engineLog) { $skipLines = (Get-Content -LiteralPath $engineLog).Count }
        # --preview is mandatory: any maximized foreground window trips the occlusion pause on purpose,
        # which leaves the frame counter at 0 and fails the smoke test for the wrong reason.
        # The video path must be quoted by hand: Start-Process -ArgumentList does not add quotes,
        # and this repo lives under a path with spaces and non-ASCII characters.
        $argLine = '--video "{0}" --preview --smoke-test' -f $Video
        $proc = Start-Process -FilePath $exe -ArgumentList $argLine -PassThru
        if (-not $proc.WaitForExit(90000)) {
            $proc.Kill()
            Report 'smoke' $false 'timed out after 90 s'
        } else {
            $passed = $false
            $frames = '(none)'
            if (Test-Path -LiteralPath $engineLog) {
                $tail = Get-Content -LiteralPath $engineLog | Select-Object -Skip $skipLines
                $passed = ($tail | Select-String -Pattern 'SMOKE PASS' -SimpleMatch -Quiet) -eq $true
                $metric = $tail | Select-String -Pattern 'METRIC frames=(\d+)' | Select-Object -Last 1
                if ($metric) { $frames = $metric.Matches[0].Groups[1].Value }
                if (-not $passed) {
                    Write-Host '--- engine.log (tail) ---'
                    $tail | Select-Object -Last 15
                }
            }
            Report 'smoke' ($proc.ExitCode -eq 0 -and $passed) "exit=$($proc.ExitCode) frames=$frames"
        }
    }
}

$results | Format-Table -AutoSize | Out-String | Write-Host
if (Test-Path -LiteralPath $engineLog) { Write-Host "engine log: $engineLog" }
if ($results | Where-Object { $_.Step -eq 'build + ctest' -and $_.Result -eq 'FAIL' }) { exit 1 }
if ($results | Where-Object { $_.Step -eq 'git diff --check' -and $_.Result -eq 'FAIL' }) { exit 2 }
if ($results | Where-Object { $_.Result -eq 'FAIL' }) { exit 3 }
Write-Host 'ALL GREEN'
exit 0
