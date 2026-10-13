param(
    [string]$Destination = "$env:LOCALAPPDATA\Programs\LiteWallpaper",
    [switch]$RemoveSettings
)
$ErrorActionPreference = 'Stop'

Get-Process LiteWallpaper -ErrorAction SilentlyContinue | Stop-Process -Force

$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
Remove-ItemProperty -Path $run -Name LiteWallpaper -ErrorAction SilentlyContinue

$startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
Remove-Item -LiteralPath (Join-Path $startMenu 'LiteWallpaper.lnk') -ErrorAction SilentlyContinue

$shell = New-Object -ComObject WScript.Shell
$desktop = $shell.SpecialFolders.Item('Desktop')
Remove-Item -LiteralPath (Join-Path $desktop 'LiteWallpaper.lnk') -ErrorAction SilentlyContinue

if (Test-Path -LiteralPath $Destination) {
    Remove-Item -LiteralPath $Destination -Recurse -Force
}

if ($RemoveSettings) {
    $settings = Join-Path $env:LOCALAPPDATA 'LiteWallpaper'
    if (Test-Path -LiteralPath $settings) {
        Remove-Item -LiteralPath $settings -Recurse -Force
    }
}

Write-Output 'LiteWallpaper removed.'
if ($RemoveSettings) { Write-Output 'Settings and logs removed too.' } else {
    Write-Output "Settings kept at $env:LOCALAPPDATA\LiteWallpaper (use -RemoveSettings to delete)."
}
