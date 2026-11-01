# 拉取构建所需的第三方依赖（不随仓库分发）：
#   1. Microsoft WebView2 SDK  —— 头文件 + x64 静态 loader（thirdparty\webview2）
#   2. WebWallGL 渲染核心     —— web\webwallgl.global.min.js（MIT）
#
# 用法：powershell -ExecutionPolicy Bypass -File scripts\fetch-deps.ps1
param(
    [string]$WebView2Version = '1.0.4314.35',
    [string]$WebWallGLVersion = '3.0.0'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$temp = Join-Path ([System.IO.Path]::GetTempPath()) ("lw-deps-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $temp | Out-Null

try {
    # ---------- WebView2 SDK ----------
    $sdk = Join-Path $root 'thirdparty\webview2'
    $header = Join-Path $sdk 'include\WebView2.h'
    if (Test-Path $header) {
        Write-Host "WebView2 SDK 已存在：$sdk"
    } else {
        $url = "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$WebView2Version/microsoft.web.webview2.$WebView2Version.nupkg"
        $zip = Join-Path $temp 'webview2.zip'
        Write-Host "下载 WebView2 SDK $WebView2Version ..."
        Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
        Expand-Archive -Path $zip -DestinationPath (Join-Path $temp 'webview2') -Force

        $native = Join-Path $temp 'webview2\build\native'
        New-Item -ItemType Directory -Force (Join-Path $sdk 'include'), (Join-Path $sdk 'lib') | Out-Null
        Copy-Item (Join-Path $native 'include\WebView2.h') (Join-Path $sdk 'include') -Force
        Copy-Item (Join-Path $native 'include\WebView2EnvironmentOptions.h') (Join-Path $sdk 'include') -Force
        Copy-Item (Join-Path $native 'x64\WebView2LoaderStatic.lib') (Join-Path $sdk 'lib') -Force
        Copy-Item (Join-Path $native 'x64\WebView2Loader.dll') (Join-Path $sdk 'lib') -Force
        Write-Host "WebView2 SDK 就绪：$sdk"
    }

    # ---------- WebWallGL ----------
    $bundle = Join-Path $root 'web\webwallgl.global.min.js'
    if (Test-Path $bundle) {
        Write-Host "WebWallGL 已存在：$bundle"
    } else {
        Write-Host "下载 WebWallGL $WebWallGLVersion ..."
        Push-Location $temp
        try {
            & npm pack "webwallgl@$WebWallGLVersion" --silent | Out-Null
            $tgz = Get-ChildItem $temp -Filter 'webwallgl-*.tgz' | Select-Object -First 1
            if (-not $tgz) { throw 'npm pack 没有产出 tgz' }
            New-Item -ItemType Directory -Force (Join-Path $temp 'wwgl') | Out-Null
            & tar -xzf $tgz.FullName -C (Join-Path $temp 'wwgl')
        } finally {
            Pop-Location
        }
        $package = Join-Path $temp 'wwgl\package'
        New-Item -ItemType Directory -Force (Join-Path $root 'web') | Out-Null
        Copy-Item (Join-Path $package 'webwallgl.global.min.js') (Join-Path $root 'web') -Force
        Copy-Item (Join-Path $package 'LICENSE') (Join-Path $root 'web\webwallgl-LICENSE.txt') -Force
        Write-Host "WebWallGL 就绪：$bundle"
    }
} finally {
    Remove-Item $temp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host '依赖准备完成。'
