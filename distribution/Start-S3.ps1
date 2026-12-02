param([Parameter(Mandatory)][string]$GamePath)
$ErrorActionPreference = 'Stop'
$game = (Resolve-Path -LiteralPath $GamePath).ProviderPath
if (-not (Test-Path -LiteralPath $game -PathType Leaf)) { throw 'Select an existing title executable.' }
$runtime = Join-Path $PSScriptRoot 'runtime/victory.exe'
& $runtime play $game --dlss off --no-framegen-ready --set S3_SANDBAR_NATIVE=1 --set S3_NATIVE_CPU_ONLY=0 --set VICTORY_DLSS=0 --set VICTORY_FRAMEGEN=0 --set VICTORY_FSR_FRAMEGEN=0 --set VICTORY_PC_FSR=0 --set VICTORY_KEEP_OLD_SHADERS=1
if ($LASTEXITCODE -ne 0) { throw "SandBar exited with code $LASTEXITCODE" }
