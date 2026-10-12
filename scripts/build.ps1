param([ValidateSet('Debug', 'Release')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio Build Tools with Desktop development with C++.' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'The MSVC C++ x64 compiler component is missing.' }
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (!(Test-Path -LiteralPath $cmake)) {
    $cmake = (Get-Command cmake -ErrorAction Stop).Source
}
& $cmake -S $projectRoot -B (Join-Path $projectRoot 'build') -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
& $cmake --build (Join-Path $projectRoot 'build') --config $Configuration --parallel
if ($LASTEXITCODE) { throw 'Compilation failed.' }
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
& $ctest --test-dir (Join-Path $projectRoot 'build') -C $Configuration --output-on-failure
if ($LASTEXITCODE) { throw 'Tests failed.' }
Write-Output (Join-Path $projectRoot "build\$Configuration\LiteWallpaper.exe")
