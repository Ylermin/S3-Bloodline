[CmdletBinding()]
param(
    [ValidateSet('Auto','VIctory','Darner')][string]$Runtime = 'Auto',
    [string]$ModsDirectory,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'scripts/Detect-Environment.ps1')
$mods = Resolve-S3ModsDirectory -Runtime $Runtime -ModsDirectory $ModsDirectory
$manifestPath = Join-Path $mods 'gta6-mod-sdk/S3.install.json'
Assert-S3PlainPath $manifestPath
if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) { throw "No managed S3 installation: $manifestPath" }
Assert-S3GameStopped
$manifestHash = (Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
if ($manifest.Version -ne 1 -or $manifest.Product -ne 'S3' -or
    (Get-S3CanonicalPath $manifest.ModsDirectory) -ne $mods -or @($manifest.Files).Count -ne 2) {
    throw 'Manifest identity or canonical installation path mismatch.'
}
$names = @($manifest.Files | ForEach-Object Name)
if (@($names | Select-Object -Unique).Count -ne 2 -or 'S3.dll' -notin $names -or 'gta6-mod-sdk.dll' -notin $names) { throw 'Unexpected manifest file set.' }
$actions = @()
foreach ($file in $manifest.Files) {
    $expectedRelative = if ($file.Name -eq 'S3.dll') { 'gta6-mod-sdk/S3.dll' } else { 'gta6-mod-sdk.dll' }
    if ($file.RelativePath -cne $expectedRelative -or $file.Sha256 -notmatch '^[A-Fa-f0-9]{64}$') { throw 'Unexpected manifest destination or hash.' }
    $destination = Get-S3CanonicalPath (Join-Path $mods $expectedRelative)
    Assert-S3PlainPath $destination
    if (-not (Test-Path -LiteralPath $destination -PathType Leaf) -or
        (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $file.Sha256) {
        throw "Installed file is missing or changed; left untouched: $destination"
    }
    $backup = $null
    if ($file.BackupRelativePath) {
        $pattern = '^gta6-mod-sdk/S3-backups/[a-f0-9]{32}-' + [regex]::Escape($file.Name) + '\.bak$'
        if ($file.BackupRelativePath -cnotmatch $pattern -or $file.OriginalSha256 -notmatch '^[A-Fa-f0-9]{64}$') { throw 'Invalid backup entry.' }
        $backup = Get-S3CanonicalPath (Join-Path $mods $file.BackupRelativePath)
        Assert-S3PlainPath $backup
        if (-not (Test-Path -LiteralPath $backup -PathType Leaf) -or
            (Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash -ne $file.OriginalSha256) { throw "Backup missing or changed: $backup" }
    } elseif ($file.OriginalSha256) { throw 'Original hash without a backup.' }
    $actions += [pscustomobject]@{ Destination = $destination; Backup = $backup; InstalledHash = $file.Sha256; OriginalHash = $file.OriginalSha256 }
}
$hostEntry = $manifest.Files | Where-Object Name -eq 'gta6-mod-sdk.dll'
if (-not $hostEntry.BackupRelativePath) {
    $otherMods = @(Get-ChildItem -LiteralPath (Join-Path $mods 'gta6-mod-sdk') -Filter '*.dll' -File -ErrorAction SilentlyContinue |
        Where-Object Name -ne 'S3.dll')
    if ($otherMods.Count) { throw 'Other SDK mods now depend on the host installed by S3. Uninstall stopped without changes; preserve that shared host and review its ownership first.' }
}
if ($DryRun) {
    $actions | Format-Table Destination, Backup -AutoSize
    Write-Host 'Dry run: only these exact files would be removed/restored; preferences and other mods remain.'
    return
}
# All destinations and backups are validated before the first change.
if ((Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash -ne $manifestHash) { throw 'Manifest changed during uninstall.' }
foreach ($action in $actions) {
    Assert-S3PlainPath $action.Destination
    if ((Get-FileHash -LiteralPath $action.Destination -Algorithm SHA256).Hash -ne $action.InstalledHash) { throw 'Destination changed during uninstall.' }
    if ($action.Backup) {
        Assert-S3PlainPath $action.Backup
        if ((Get-FileHash -LiteralPath $action.Backup -Algorithm SHA256).Hash -ne $action.OriginalHash) { throw 'Backup changed during uninstall.' }
        Copy-Item -LiteralPath $action.Backup -Destination $action.Destination -Force
        if ((Get-FileHash -LiteralPath $action.Destination -Algorithm SHA256).Hash -ne $action.OriginalHash) { throw 'Restoration verification failed; backup retained.' }
        Remove-Item -LiteralPath $action.Backup
    } else {
        Remove-Item -LiteralPath $action.Destination
    }
}
Remove-Item -LiteralPath $manifestPath
Write-Host 'S3 uninstalled; original DLLs restored when backed up. Other mods, folders, logs and user preferences were preserved.'
