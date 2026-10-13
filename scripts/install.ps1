param(
    [string]$ExePath = (Join-Path $PSScriptRoot 'LiteWallpaper.exe'),
    [string]$Destination = "$env:LOCALAPPDATA\Programs\LiteWallpaper",
    [switch]$Autostart,
    [switch]$DesktopShortcut
)
$ErrorActionPreference = 'Stop'

if (!(Test-Path -LiteralPath $ExePath)) {
    throw "LiteWallpaper.exe not found at '$ExePath'. Build first or pass -ExePath."
}

# Stop a running copy so the file is not locked while upgrading.
Get-Process LiteWallpaper -ErrorAction SilentlyContinue | Stop-Process -Force

New-Item -ItemType Directory -Path $Destination -Force | Out-Null
Copy-Item -LiteralPath $ExePath -Destination $Destination -Force

$uninstall = Join-Path $PSScriptRoot 'uninstall.ps1'
if (Test-Path -LiteralPath $uninstall) {
    Copy-Item -LiteralPath $uninstall -Destination $Destination -Force
}

$shell = New-Object -ComObject WScript.Shell
$target = Join-Path $Destination 'LiteWallpaper.exe'

$startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
$link = $shell.CreateShortcut((Join-Path $startMenu 'LiteWallpaper.lnk'))
$link.TargetPath = $target
$link.WorkingDirectory = $Destination
$link.Description = 'LiteWallpaper - lightweight animated wallpaper'
$link.Save()

if ($DesktopShortcut) {
    $desktop = $shell.SpecialFolders.Item('Desktop')
    $link = $shell.CreateShortcut((Join-Path $desktop 'LiteWallpaper.lnk'))
    $link.TargetPath = $target
    $link.WorkingDirectory = $Destination
    $link.Description = 'LiteWallpaper - lightweight animated wallpaper'
    $link.Save()
}

if ($Autostart) {
    $run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    if (!(Test-Path $run)) { New-Item -Path $run -Force | Out-Null }
    Set-ItemProperty -Path $run -Name LiteWallpaper -Value ('"{0}"' -f $target)
}

Write-Output "Installed to $Destination"
if ($Autostart) { Write-Output 'Autostart enabled for the current user.' }
Write-Output 'Launch it from the Start Menu: LiteWallpaper'
