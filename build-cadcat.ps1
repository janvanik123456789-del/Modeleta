# CADCAT build: the same VsDevCmd environment as configure-cadcat.ps1
# (Ninja + cl need INCLUDE/LIB on PATH, cargo needs link.exe).
# Run:  .\build-cadcat.ps1 [-Target cadcat] [-Clean]
param(
    [string]$Target = 'cadcat',
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root 'build\dev'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools not found' }
$vsdev = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'

if ($Clean -and (Test-Path $build)) { Remove-Item -LiteralPath $build -Recurse -Force }

$command = "`"$vsdev`" -arch=x64 -host_arch=x64 -no_logo & chcp 65001 >nul & cmake --build `"$build`" --target $Target"
& cmd.exe /c $command
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
Write-Host "built: $build\modeleta.exe" -ForegroundColor Green

# The exe needs its DLLs next to it (Qt + OCCT) to start by double-click.
& (Join-Path $PSScriptRoot 'deploy-cadcat.ps1')
