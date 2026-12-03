[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$PortableZip,
    [Parameter(Mandatory)][ValidatePattern('^[a-fA-F0-9]{64}$')][string]$ExpectedSha256,
    [string]$OutputDirectory = (Join-Path $PSScriptRoot '../dist/manager-preview')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$PortableZip = (Resolve-Path -LiteralPath $PortableZip).ProviderPath
if ((Get-FileHash -LiteralPath $PortableZip -Algorithm SHA256).Hash -ne $ExpectedSha256) { throw 'Portable payload SHA256 mismatch.' }
$project = Join-Path $PSScriptRoot 'wpf/Bloodline.Manager.csproj'
$payload = Join-Path $PSScriptRoot 'wpf/payload.zip'
$work = Join-Path ([IO.Path]::GetTempPath()) ('S3-manager-build-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    Expand-Archive -LiteralPath $PortableZip -DestinationPath $work
    foreach ($rel in @('bin/Release/S3.dll','bin/Release/gta6-mod-sdk.dll','runtime/victory.exe','install.ps1','uninstall.ps1','scripts/Detect-Environment.ps1','scripts/Set-S3Mode.ps1')) {
        if (-not (Test-Path -LiteralPath (Join-Path $work $rel) -PathType Leaf)) { throw "Portable payload missing $rel" }
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'wpf/Manage-Mod.ps1') -Destination (Join-Path $work 'Manage-Mod.ps1')
    if (Test-Path -LiteralPath $payload) { Remove-Item -LiteralPath $payload }
    Compress-Archive -Path (Join-Path $work '*') -DestinationPath $payload -CompressionLevel Optimal
    $publish = Join-Path $work 'publish-output'
    & dotnet publish $project -c Release -r win-x64 --self-contained true -o $publish -p:DebugType=none -p:DebugSymbols=false
    if ($LASTEXITCODE -ne 0) { throw 'WPF publish failed.' }
    $exe = Join-Path $publish 'S3-Bloodline-Manager.exe'
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'Manager executable missing.' }
    New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
    $out = Join-Path $OutputDirectory 'S3-v0.1.4-manager-preview.exe'
    Copy-Item -LiteralPath $exe -Destination $out -Force
    '{0}  {1}' -f (Get-FileHash -LiteralPath $out -Algorithm SHA256).Hash.ToLowerInvariant(),(Split-Path -Leaf $out) | Set-Content -LiteralPath (Join-Path $OutputDirectory 'SHA256SUMS.txt') -Encoding ascii
    Write-Host "Built unsigned manager preview: $out"
} finally {
    # Only the unique build-owned temporary directory is removed.
    Remove-Item -LiteralPath $work -Recurse -Force
}
