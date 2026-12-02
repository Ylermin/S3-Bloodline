param([Parameter(Mandatory)][string]$SandBarRoot, [switch]$SkipSetup)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$SandBarRoot = (Resolve-Path -LiteralPath $SandBarRoot).ProviderPath
$dist = Join-Path $root 'dist'
$portable = Join-Path $dist 'portable'
if (Test-Path -LiteralPath $portable) { throw 'dist/portable already exists; choose a fresh build directory.' }
New-Item -ItemType Directory -Path (Join-Path $portable 'bin/Release'),(Join-Path $portable 'runtime'),(Join-Path $portable 'scripts') -Force | Out-Null
foreach ($name in 'S3.dll','gta6-mod-sdk.dll') { Copy-Item -LiteralPath (Join-Path $root "bin/Release/$name") -Destination (Join-Path $portable 'bin/Release') }
Copy-Item -LiteralPath (Join-Path $SandBarRoot 'target/release/victory.exe') -Destination (Join-Path $portable 'runtime')
foreach ($name in 'install.ps1','uninstall.ps1','README.md','LICENSE') { Copy-Item -LiteralPath (Join-Path $root $name) -Destination $portable }
Copy-Item -LiteralPath (Join-Path $root 'LICENSES') -Destination $portable -Recurse
foreach ($name in 'Set-S3Mode.ps1','Detect-Environment.ps1') { Copy-Item -LiteralPath (Join-Path $root "scripts/$name") -Destination (Join-Path $portable 'scripts') }
foreach ($name in 'Install-Mod.ps1','Start-S3.ps1') { Copy-Item -LiteralPath (Join-Path $root "distribution/$name") -Destination $portable }
Compress-Archive -Path (Join-Path $portable '*') -DestinationPath (Join-Path $dist 'S3-v0.1.3-portable.zip')
if (-not $SkipSetup) {
    $iscc = Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6/ISCC.exe'
    if (-not (Test-Path -LiteralPath $iscc)) { throw 'Install Inno Setup 6 or pass -SkipSetup.' }
    & $iscc (Join-Path $root 'installer/S3.iss')
    if ($LASTEXITCODE -ne 0) { throw 'Setup build failed.' }
}
# Archive the exact modified SandBar tree, including the added Rust module.
& git -C $SandBarRoot add -- crates/victory-gpu/src/host.rs crates/victory-gpu/src/host/s3_native.rs
if ($LASTEXITCODE -ne 0) { throw 'SandBar source staging failed.' }
$tree = & git -C $SandBarRoot write-tree
if ($LASTEXITCODE -ne 0) { throw 'SandBar source tree failed.' }
& git -C $SandBarRoot archive --format=zip --prefix=SandBar-v0.3.0-S3/ "--output=$(Join-Path $dist 'SandBar-v0.3.0-S3-source.zip')" $tree
if ($LASTEXITCODE -ne 0) { throw 'SandBar source archive failed.' }
Get-ChildItem -LiteralPath $dist -File | Where-Object Name -ne 'SHA256SUMS.txt' | Sort-Object Name | ForEach-Object { '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant(),$_.Name } | Set-Content -LiteralPath (Join-Path $dist 'SHA256SUMS.txt') -Encoding ascii
