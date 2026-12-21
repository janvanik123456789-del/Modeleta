# CADCAT build configure: reuses the Mitcad machine environment instead of
# rebuilding the ~40 GB of dependencies:
#   * Qt:            C:\dev\Qt\6.12.0\msvc2022_64
#   * vcpkg:         C:\dev\vcpkg (toolchain), but in CLASSIC mode against
#                    Mitcad's already-installed tree (its build\dev\vcpkg_installed)
#                    - no OCCT rebuild, no manifest install.
#   * Rust:          rustup's default toolchain (crates compile fresh into
#                    CADCAT\build\dev\cargo; the ~/.cargo registry cache is
#                    shared, so nothing is re-downloaded).
# Run:  .\configure-cadcat.ps1 [-BuildType Debug|RelWithDebInfo] [-Fresh]
param(
    # RelWithDebInfo, not Debug: cargo builds the crates' C++ (cxx) with
    # the release CRT, and Mitcad's own build is RelWithDebInfo too - a
    # Debug C++ tree would fail to link against mitcad_ffi (LNK2038).
    [string]$BuildType = 'RelWithDebInfo',
    [switch]$Fresh
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root "build\dev"

# Other places: set MODELETA_QT, MODELETA_VCPKG, MODELETA_VCPKG_INSTALLED.
$qt = if ($env:MODELETA_QT) { $env:MODELETA_QT } else { 'C:\dev\Qt\6.12.0\msvc2022_64' }
$vcpkg = if ($env:MODELETA_VCPKG) { $env:MODELETA_VCPKG } else { 'C:\dev\vcpkg' }
# Mitcad's installed vcpkg tree (30 GB): shared read-only with CADCAT.
$occt_tree = if ($env:MODELETA_VCPKG_INSTALLED) { $env:MODELETA_VCPKG_INSTALLED } else {
    Join-Path $root '..\VZORY\Mitcad-main\build\dev\vcpkg_installed\x64-windows'
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools not found' }
$vsdev = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'

if ($Fresh -and (Test-Path $build)) { Remove-Item -LiteralPath $build -Recurse -Force }
New-Item -ItemType Directory -Force -Path $build | Out-Null

$prefix = "$qt;$occt_tree"
$cmake = @(
    '-S', "`"$root`"",
    '-B', "`"$build`"",
    '-G', 'Ninja',
    "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake",
    '-DVCPKG_MANIFEST_MODE=OFF',
    '-DBUILD_TESTING=OFF',
    "-DCMAKE_PREFIX_PATH=`"$prefix`""
) -join ' '

# VsDevCmd gives cl/ninja on PATH; the UTF-8 code page for CMake's output.
$command = "`"$vsdev`" -arch=x64 -host_arch=x64 -no_logo & chcp 65001 >nul & cmake $cmake"
& cmd.exe /c $command
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }
Write-Host "configured: $build" -ForegroundColor Green
