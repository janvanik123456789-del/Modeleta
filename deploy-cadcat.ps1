# Deploys the runtime next to modeleta.exe so the exe starts by double-click,
# with no PATH setup: Qt (windeployqt, incl. the platforms plugin) and the
# shared vcpkg tree's DLLs (OCCT, freetype, ...). build-cadcat.ps1 runs
# this at the end; run it again after deleting build\dev.
#   Usage:  .\deploy-cadcat.ps1
param()

$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build\dev'
$exe = Join-Path $build 'modeleta.exe'
if (-not (Test-Path $exe)) { throw "not built yet: $exe (run build-cadcat.ps1)" }

$qt = if ($env:MODELETA_QT) { $env:MODELETA_QT } else { 'C:\dev\Qt\6.12.0\msvc2022_64' }
& "$qt\bin\windeployqt.exe" --release --no-translations $exe | Out-Null
# windeployqt returns 1 when it merely warns (unresolvable optional deps);
# the real proof is the Qt runtime next to the exe:
if (-not (Test-Path (Join-Path $build 'Qt6Core.dll'))) {
    throw 'windeployqt did not deploy Qt6Core.dll'
}

# The offscreen platform (no window on the screen): the tests of the main window run with it. Without the plugin Qt asks
# in a box of the system and the run waits for a click.
Copy-Item "$qt\plugins\platforms\qoffscreen.dll" (Join-Path $build 'platforms') -Force

$occt_tree = if ($env:MODELETA_VCPKG_INSTALLED) { $env:MODELETA_VCPKG_INSTALLED } else {
    Join-Path $PSScriptRoot '..\VZORY\Mitcad-main\build\dev\vcpkg_installed\x64-windows'
}
$occt_bin = Join-Path $occt_tree 'bin'
Copy-Item (Join-Path $occt_bin '*.dll') $build -Force

# The fonts of the drawings' texts (SIL OFL: Liberation; Apache-2.0: Droid Sans), the same files the kernel embeds in a PDF; the
# application loads them at run time so that the sheet shows what the PDF holds.
$fonts = Join-Path $build 'fonts'
New-Item -ItemType Directory -Force $fonts | Out-Null
foreach ($dir in 'liberation', 'droid-sans', 'noto', 'roboto', 'plex', 'stix') {
    Copy-Item (Join-Path $PSScriptRoot "third_party\fonts\$dir\*.ttf") $fonts -Force
}

$deployed = (Get-ChildItem $build -Filter '*.dll').Count
Write-Host "deployed $deployed runtime dlls next to $exe" -ForegroundColor Green
