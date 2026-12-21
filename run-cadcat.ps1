# CADCAT launcher. The runtime DLLs (Qt, OCCT) sit next to the exe after
# deploy-cadcat.ps1, so no PATH setup is needed here; this is only a
# convenience for arguments and exit codes.
#   Usage:  .\run-cadcat.ps1 [--smoke file.mitpart | file.mitpart | args...]
param([Parameter(ValueFromRemainingArguments)] [string[]]$ExeArgs)

$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'build\dev\modeleta.exe'
if (-not (Test-Path $exe)) { throw "not built yet: $exe (run build-cadcat.ps1)" }
& $exe @ExeArgs
exit $LASTEXITCODE
