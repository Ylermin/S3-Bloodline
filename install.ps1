[CmdletBinding()]
param(
    [ValidateSet('Auto','VIctory','Darner')][string]$Runtime = 'Auto',
    [string]$ModsDirectory,
    [string]$SourceDirectory,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'scripts/Detect-Environment.ps1')
if (-not $SourceDirectory) { $SourceDirectory = Join-Path $PSScriptRoot 'bin/Release' }
$mods = Resolve-S3ModsDirectory -Runtime $Runtime -ModsDirectory $ModsDirectory
$pluginDirectory = Join-Path $mods 'gta6-mod-sdk'
$manifestPath = Join-Path $pluginDirectory 'S3.install.json'
$externalMode = Join-Path $pluginDirectory 'external-window.txt'
if (Test-Path -LiteralPath $externalMode) {
    throw "The SDK is configured for an external window ($externalMode). Remove that opt-in manually before installing the in-game S3 overlay."
}
if (Test-Path -LiteralPath $manifestPath) { throw 'S3 installation manifest already exists. Uninstall that managed installation before upgrading.' }
Assert-S3GameStopped
$policyPath = Join-Path $pluginDirectory 's3-runtime.ini'
if (Test-Path -LiteralPath $policyPath) { throw "Existing runtime policy: $policyPath. Back it up outside the mods folder before a fresh diagnostic installation." }
Assert-S3PlainPath $pluginDirectory
$transactionId = [guid]::NewGuid().ToString('N')
$files = @()
foreach ($name in @('gta6-mod-sdk.dll', 'S3.dll')) {
    $source = Get-S3CanonicalPath (Join-Path $SourceDirectory $name)
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "Build output missing: $source" }
    $pe = Get-S3PeIdentity $source
    if (-not $pe.IsX64) { throw "Build output is not an AMD64 PE32+ image: $source" }
    $relative = if ($name -eq 'S3.dll') { 'gta6-mod-sdk/S3.dll' } else { 'gta6-mod-sdk.dll' }
    $destination = Get-S3CanonicalPath (Join-Path $mods $relative)
    Assert-S3PlainPath $destination
    if ($source -eq $destination) { throw 'Source and installation destination must differ.' }
    $existing = Test-Path -LiteralPath $destination -PathType Leaf
    if ((Test-Path -LiteralPath $destination) -and -not $existing) { throw "Destination is not a regular file: $destination" }
    $backupRelative = if ($existing) { "gta6-mod-sdk/S3-backups/$transactionId-$name.bak" } else { $null }
    $files += [pscustomobject]@{
        Name = $name
        Source = $source
        RelativePath = $relative
        Sha256 = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
        BackupRelativePath = $backupRelative
        OriginalSha256 = $(if ($existing) { (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash } else { $null })
    }
}
$plan = [pscustomobject]@{
    Version = 1
    Product = 'S3'
    InstalledAt = [DateTimeOffset]::Now.ToString('o')
    ModsDirectory = $mods
    Files = @($files | Select-Object Name, RelativePath, Sha256, BackupRelativePath, OriginalSha256)
}
Write-Warning 'S3 0.1.3 requires the separately patched VIctory SandBar v0.3.0 runtime. Other runtimes and unmodified SandBar are unsupported.'
if ($DryRun) {
    $plan | ConvertTo-Json -Depth 6
    Write-Host 'Dry run: no files changed.'
    return
}
$changed = @()
try {
    New-Item -ItemType Directory -Path $pluginDirectory -Force | Out-Null
    foreach ($file in $files) {
        $destination = Join-Path $mods $file.RelativePath
        Assert-S3PlainPath $destination
        # Refuse races between preflight and backup/replacement.
        if ($file.OriginalSha256) {
            if (-not (Test-Path -LiteralPath $destination -PathType Leaf) -or
                (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $file.OriginalSha256) {
                throw "Existing file changed during installation: $destination"
            }
            $backup = Join-Path $mods $file.BackupRelativePath
            Assert-S3PlainPath $backup
            New-Item -ItemType Directory -Path (Split-Path -Parent $backup) -Force | Out-Null
            if (Test-Path -LiteralPath $backup) { throw "Backup collision: $backup" }
            Copy-Item -LiteralPath $destination -Destination $backup
            if ((Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash -ne $file.OriginalSha256) { throw 'Backup verification failed.' }
        } elseif (Test-Path -LiteralPath $destination) {
            throw "A new file appeared during installation: $destination"
        }
        $changed += $file
        Copy-Item -LiteralPath $file.Source -Destination $destination -Force
        if ((Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $file.Sha256) { throw "Installed hash mismatch: $destination" }
    }
    Assert-S3PlainPath $manifestPath
    if (Test-Path -LiteralPath $manifestPath) { throw 'A manifest appeared during installation.' }
    $plan | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $manifestPath -Encoding UTF8
    $saved = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    if ($saved.Product -ne 'S3' -or $saved.Files.Count -ne 2) { throw 'Manifest verification failed.' }
} catch {
    $failure = $_
    foreach ($file in $changed) {
        $destination = Join-Path $mods $file.RelativePath
        try {
            Assert-S3PlainPath $destination
            if ((Test-Path -LiteralPath $destination -PathType Leaf) -and
                (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $file.Sha256) {
                Write-Warning "Rollback left a changed/partial file untouched; inspect it with its backup: $destination"
                continue
            }
            if ($file.BackupRelativePath) {
                $backup = Join-Path $mods $file.BackupRelativePath
                Assert-S3PlainPath $backup
                if ((Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash -eq $file.OriginalSha256) {
                    Copy-Item -LiteralPath $backup -Destination $destination -Force
                }
            } elseif (Test-Path -LiteralPath $destination -PathType Leaf) {
                Remove-Item -LiteralPath $destination
            }
        } catch { Write-Warning "Rollback needs inspection at $destination : $($_.Exception.Message)" }
    }
    throw $failure
}
Write-Host "Installed S3: $pluginDirectory"
Write-Host 'Safe Mode is the default when s3-runtime.ini is absent. Use scripts/Set-S3Mode.ps1 with the runtime stopped.'
Write-Host 'Original files, when present, were backed up and recorded in S3.install.json. No game executable was modified.'
