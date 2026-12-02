$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'scripts/Detect-Environment.ps1')
Assert-S3GameStopped
if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'runtime/victory.exe') -PathType Leaf)) { throw 'Patched SandBar runtime missing.' }
& (Join-Path $PSScriptRoot 'install.ps1') -Runtime VIctory
& (Join-Path $PSScriptRoot 'scripts/Set-S3Mode.ps1') -Runtime VIctory -Mode Full -Feature WorldClock -FrameGenerationDisabled -TraceDx
Write-Host 'Installed. Initial feature: WorldClock only. Enable other groups explicitly after testing.'
