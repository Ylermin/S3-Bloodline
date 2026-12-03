[CmdletBinding()]
param([Parameter(Mandatory)][string]$PortableZip)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = Join-Path ([IO.Path]::GetTempPath()) ('S3-manager-test-' + [guid]::NewGuid().ToString('N'))
$previous = [Environment]::GetEnvironmentVariable('VICTORY_HOME','Process')
New-Item -ItemType Directory -Path $root | Out-Null
try {
    $package = Join-Path $root 'package'
    Expand-Archive -LiteralPath $PortableZip -DestinationPath $package
    $env:VICTORY_HOME = Join-Path $root 'victory'
    $mods = Join-Path $env:VICTORY_HOME 'mods'
    $plugin = Join-Path $mods 'gta6-mod-sdk'
    $recovery = Join-Path $root 'recovery'
    $policy = Join-Path $plugin 's3-runtime.ini'
    $manifest = Join-Path $plugin 'S3.install.json'
    $mod = Join-Path $plugin 'S3.dll'
    $hostDll = Join-Path $mods 'gta6-mod-sdk.dll'
    $backend = Join-Path $PSScriptRoot 'wpf/Manage-Mod.ps1'
    function Run([string]$action,[int]$mask=2) {
        & $backend -Action $action -PackageRoot $package -RecoveryRoot $recovery -FeatureMask $mask
    }
    function Check([bool]$value,[string]$message) { if (-not $value) { throw $message }; Write-Host "PASS: $message" }
    New-Item -ItemType Directory -Path $plugin -Force | Out-Null
    $old = '# previous experimental S3 settings'
    Set-Content -LiteralPath $policy -Value $old
    $initial = Run Inspect | ConvertFrom-Json
    Check (-not $initial.Managed -and -not $initial.Conflict) 'Old policy is recognized without a manifest'
    Run Install
    Check ((Test-Path -LiteralPath $manifest) -and (Test-Path -LiteralPath $mod) -and (Test-Path -LiteralPath $hostDll)) 'Install creates managed files'
    $copies = @(Get-ChildItem -LiteralPath $recovery -Filter '*.bak' -File -Recurse)
    Check (@($copies | Where-Object { (Get-Content -LiteralPath $_.FullName -Raw).Trim() -eq $old }).Count -gt 0) 'Stale policy is saved outside mods'
    Run Verify
    Run Configure 3
    Check ((Get-Content -LiteralPath $policy -Raw) -match 'feature_mask=3') 'Feature mask configured'
    Run Reset
    Check ((Get-Content -LiteralPath $policy -Raw) -match 'feature_mask=2') 'Reset enables only WorldClock'
    Run Update 3
    Run Verify
    Check ((Get-Content -LiteralPath $policy -Raw) -match 'feature_mask=3') 'Update retains selected feature mask'
    Remove-Item -LiteralPath $mod
    $missing = Run Inspect | ConvertFrom-Json
    Check ($missing.Missing -and -not $missing.Conflict) 'Missing DLL detected'
    Run Repair
    Run Verify
    Check (Test-Path -LiteralPath $mod -PathType Leaf) 'Repair restores matching DLL'
    $other = Join-Path $plugin 'OtherMod.dll'
    Set-Content -LiteralPath $other -Value 'unrelated'
    $refused = $false
    try { Run Uninstall } catch { $refused = $true }
    Check ($refused -and (Test-Path -LiteralPath $other) -and (Test-Path -LiteralPath $mod)) 'Other SDK mod prevents destructive uninstall'
    Remove-Item -LiteralPath $other
    Add-Content -LiteralPath $mod -Value 'changed'
    $conflict = Run Inspect | ConvertFrom-Json
    Check $conflict.Conflict 'Modified DLL detected'
    $refused = $false
    try { Run Repair } catch { $refused = $true }
    Check $refused 'Repair refuses changed DLL'
    Copy-Item -LiteralPath (Join-Path $package 'bin/Release/S3.dll') -Destination $mod -Force
    Run Uninstall
    Check (-not (Test-Path -LiteralPath $manifest) -and -not (Test-Path -LiteralPath $mod) -and -not (Test-Path -LiteralPath $hostDll) -and -not (Test-Path -LiteralPath $policy)) 'Uninstall removes managed DLLs and active policy'
    Run Install
    Run Verify
    Run Uninstall
    Check $true 'Reinstall after uninstall works'
} finally {
    [Environment]::SetEnvironmentVariable('VICTORY_HOME',$previous,'Process')
    Remove-Item -LiteralPath $root -Recurse -Force
}
