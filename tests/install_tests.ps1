param([Parameter(Mandatory)][string]$ScratchRoot)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$project = Split-Path -Parent $PSScriptRoot
$scratch = [IO.Path]::GetFullPath($ScratchRoot)
New-Item -ItemType Directory -Force -Path $scratch | Out-Null
$testRoot = Join-Path $scratch ([guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
$mods = Join-Path $testRoot 'mods'
$plugin = Join-Path $mods 'gta6-mod-sdk'
New-Item -ItemType Directory -Path $plugin -Force | Out-Null
$hostDll = Join-Path $mods 'gta6-mod-sdk.dll'
$s3Dll = Join-Path $plugin 'S3.dll'
$untouched = Join-Path $plugin 'unrelated.txt'
[IO.File]::WriteAllText($hostDll, 'previous host fixture')
[IO.File]::WriteAllText($untouched, 'preserve me')
$oldHash = (Get-FileHash -LiteralPath $hostDll).Hash
$source = Join-Path $project 'bin/Release'
$checks = 0
function Check([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw $Message }
    $script:checks++
}
& (Join-Path $project 'install.ps1') -ModsDirectory $mods -SourceDirectory $source -DryRun | Out-Null
Check (-not (Test-Path -LiteralPath $s3Dll)) 'DryRun wrote S3.dll'
Check ((Get-FileHash -LiteralPath $hostDll).Hash -eq $oldHash) 'DryRun changed existing SDK'
& (Join-Path $project 'install.ps1') -ModsDirectory $mods -SourceDirectory $source | Out-Null
Check ((Get-FileHash -LiteralPath $s3Dll).Hash -eq (Get-FileHash -LiteralPath (Join-Path $source 'S3.dll')).Hash) 'S3 copy hash mismatch'
$manifestPath = Join-Path $plugin 'S3.install.json'
$manifestText = Get-Content -LiteralPath $manifestPath -Raw
$manifest = $manifestText | ConvertFrom-Json
Check ($manifest.Files.Count -eq 2) 'Manifest missing entries'
# A modified installed DLL must prevent all uninstall writes.
[IO.File]::AppendAllText($s3Dll, 'tampered')
$blocked = $false
try { & (Join-Path $project 'uninstall.ps1') -ModsDirectory $mods | Out-Null } catch { $blocked = $true }
Check $blocked 'Modified file was not rejected'
Check ((Get-FileHash -LiteralPath $hostDll).Hash -eq (Get-FileHash -LiteralPath (Join-Path $source 'gta6-mod-sdk.dll')).Hash) 'Failed preflight modified host'
Copy-Item -LiteralPath (Join-Path $source 'S3.dll') -Destination $s3Dll -Force
# A forged relative destination cannot escape the installation.
$manifest.Files[0].RelativePath = '../outside.dll'
$manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $manifestPath -Encoding UTF8
$blocked = $false
try { & (Join-Path $project 'uninstall.ps1') -ModsDirectory $mods | Out-Null } catch { $blocked = $true }
Check $blocked 'Manifest path traversal was not rejected'
[IO.File]::WriteAllText($manifestPath, $manifestText)
& (Join-Path $project 'uninstall.ps1') -ModsDirectory $mods -DryRun | Out-Null
Check (Test-Path -LiteralPath $s3Dll) 'Uninstall DryRun removed DLL'
& (Join-Path $project 'uninstall.ps1') -ModsDirectory $mods | Out-Null
Check (-not (Test-Path -LiteralPath $s3Dll)) 'S3.dll was not removed'
Check ((Get-FileHash -LiteralPath $hostDll).Hash -eq $oldHash) 'Original SDK was not restored'
Check ((Get-Content -LiteralPath $untouched -Raw) -eq 'preserve me') 'Unrelated file changed'
Check (-not (Test-Path -LiteralPath $manifestPath)) 'Manifest not removed'
# First install discovery must work before the native mods folder has been created.
. (Join-Path $project 'scripts/Detect-Environment.ps1')
$savedLocal = $env:LOCALAPPDATA
$savedOverride = [Environment]::GetEnvironmentVariable('VICTORY_HOME')
try {
    $env:LOCALAPPDATA = Join-Path $testRoot 'local'
    [Environment]::SetEnvironmentVariable('VICTORY_HOME', $null)
    $runtimeData = Join-Path $env:LOCALAPPDATA 'victory'
    New-Item -ItemType Directory -Force -Path $runtimeData | Out-Null
    Check ((Resolve-S3ModsDirectory) -eq (Get-S3CanonicalPath (Join-Path $runtimeData 'mods'))) 'First install auto-discovery failed'
    $override = Join-Path $testRoot 'custom-home'
    [Environment]::SetEnvironmentVariable('VICTORY_HOME', $override)
    Check ((Resolve-S3ModsDirectory -Runtime VIctory) -eq (Get-S3CanonicalPath (Join-Path $override 'mods'))) 'VICTORY_HOME ignored'
} finally {
    $env:LOCALAPPDATA = $savedLocal
    [Environment]::SetEnvironmentVariable('VICTORY_HOME', $savedOverride)
}
# Exact, fresh test directory only; guard against recursive deletion outside scratch.
$resolved = (Resolve-Path -LiteralPath $testRoot).Path
if ((Split-Path -Parent $resolved) -ne (Resolve-Path -LiteralPath $scratch).Path) { throw 'Cleanup containment failed' }
Remove-Item -LiteralPath $resolved -Recurse -Force
Write-Host "Installer tests: $checks checks passed; no real runtime modified."
