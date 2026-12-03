[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Inspect','Install','Update','Repair','Uninstall','Configure','Reset','Verify')][string]$Action,
    [Parameter(Mandatory)][string]$PackageRoot,
    [ValidateRange(0,127)][int]$FeatureMask = 2,
    [Parameter(Mandatory)][string]$RecoveryRoot
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PackageRoot 'scripts/Detect-Environment.ps1')
$mods = Resolve-S3ModsDirectory -Runtime VIctory
$plugin = Join-Path $mods 'gta6-mod-sdk'
$manifest = Join-Path $plugin 'S3.install.json'
$policy = Join-Path $plugin 's3-runtime.ini'
$dest = @{'S3.dll'=(Join-Path $plugin 'S3.dll');'gta6-mod-sdk.dll'=(Join-Path $mods 'gta6-mod-sdk.dll')}
$source = @{}
foreach ($name in $dest.Keys) {
    $source[$name] = Join-Path $PackageRoot "bin/Release/$name"
    Assert-S3PlainPath $dest[$name]
}
Assert-S3PlainPath $manifest
Assert-S3PlainPath $policy
$RecoveryRoot = Get-S3CanonicalPath $RecoveryRoot
Assert-S3PlainPath $RecoveryRoot
if ($RecoveryRoot -eq $mods -or $RecoveryRoot.StartsWith($mods + '\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Recovery must be outside the mods directory.' }
function Hash([string]$p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash }
function Read-Managed {
    if (-not (Test-Path -LiteralPath $manifest -PathType Leaf)) { throw 'No managed S3 installation.' }
    $m = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
    if ($m.Version -ne 1 -or $m.Product -ne 'S3' -or (Get-S3CanonicalPath $m.ModsDirectory) -ne $mods -or @($m.Files).Count -ne 2) { throw 'Invalid S3 manifest.' }
    $seen = @{}
    foreach ($f in $m.Files) {
        if (-not $dest.ContainsKey([string]$f.Name) -or $seen.ContainsKey([string]$f.Name)) { throw 'Unexpected manifest file.' }
        $seen[[string]$f.Name] = $true
        $rel = if ($f.Name -eq 'S3.dll') { 'gta6-mod-sdk/S3.dll' } else { 'gta6-mod-sdk.dll' }
        if ($f.RelativePath -cne $rel -or $f.Sha256 -notmatch '^[a-fA-F0-9]{64}$') { throw 'Invalid manifest destination or hash.' }
        if ($f.BackupRelativePath) {
            $pattern = '^gta6-mod-sdk/S3-backups/[a-f0-9]{32}-' + [regex]::Escape($f.Name) + '\.bak$'
            if ($f.BackupRelativePath -cnotmatch $pattern -or $f.OriginalSha256 -notmatch '^[a-fA-F0-9]{64}$') { throw 'Invalid backup entry.' }
            $b = Join-Path $mods $f.BackupRelativePath
            Assert-S3PlainPath $b
            if (-not (Test-Path -LiteralPath $b -PathType Leaf) -or (Hash $b) -ne $f.OriginalSha256) { throw 'Original DLL backup missing or modified.' }
        } elseif ($f.OriginalSha256) { throw 'Original hash without backup.' }
    }
    return $m
}
function Read-Mask {
    if (Test-Path -LiteralPath $policy -PathType Leaf) {
        $raw = Get-Content -LiteralPath $policy -Raw
        if ($raw -match '(?m)^feature_mask=(\d+)\s*$' -and [int]$Matches[1] -le 127) { return [int]$Matches[1] }
    }
    return 2
}
if ($Action -eq 'Inspect') {
    $state = 'Not installed'
    $managed = Test-Path -LiteralPath $manifest -PathType Leaf
    $missing = $false
    $conflict = $false
    if ($managed) {
        try {
            $m = Read-Managed
            foreach ($f in $m.Files) {
                if (-not (Test-Path -LiteralPath $dest[$f.Name] -PathType Leaf)) { $missing = $true }
                elseif ((Hash $dest[$f.Name]) -ne $f.Sha256) { $conflict = $true }
            }
            $state = if ($conflict) { 'Managed files changed; review required' } elseif ($missing) { 'Managed installation needs repair' } else { 'Managed installation detected' }
        } catch { $conflict = $true; $state = 'Manifest or backups invalid: ' + $_.Exception.Message }
    } elseif ((Test-Path -LiteralPath $dest['S3.dll']) -or (Test-Path -LiteralPath $dest['gta6-mod-sdk.dll'])) {
        $conflict = $true; $state = 'Unmanaged SDK or S3 files detected; manual review required'
    } elseif (Test-Path -LiteralPath $policy) { $state = 'Old S3 configuration found; it will be backed up' }
    [pscustomobject]@{ State=$state; Managed=[bool]$managed; Missing=$missing; Conflict=$conflict; FeatureMask=(Read-Mask) } | ConvertTo-Json -Compress
    return
}
Assert-S3GameStopped
if ($Action -eq 'Verify') {
    $m = Read-Managed
    foreach ($f in $m.Files) {
        if (-not (Test-Path -LiteralPath $dest[$f.Name] -PathType Leaf) -or (Hash $dest[$f.Name]) -ne $f.Sha256 -or (Hash $source[$f.Name]) -ne $f.Sha256) { throw 'Installed DLLs do not match this verified package. Use Update or Repair.' }
    }
    Write-Output 'Installed package verified.'
    return
}
# The existing SDK host may be shared. Refuse rather than interfere with another mod.
if ($Action -in @('Install','Update','Repair','Uninstall')) {
    $other = @(Get-ChildItem -LiteralPath $plugin -Filter '*.dll' -File -ErrorAction SilentlyContinue | Where-Object Name -ne 'S3.dll')
    if ($other.Count) { throw 'Other SDK mods detected. Review the shared host manually before changing S3.' }
}
$m = $null
if ($Action -eq 'Install') {
    if (Test-Path -LiteralPath $manifest) { throw 'S3 already installed. Use Update.' }
    foreach ($p in $dest.Values) { if (Test-Path -LiteralPath $p) { throw 'Unmanaged SDK or S3 file detected; no changes made.' } }
} else {
    $m = Read-Managed
    foreach ($f in $m.Files) {
        $p = $dest[$f.Name]
        if (Test-Path -LiteralPath $p -PathType Leaf) {
            if ((Hash $p) -ne $f.Sha256) { throw "Managed DLL changed; left untouched: $($f.Name)" }
        } elseif ($Action -ne 'Repair' -or (Hash $source[$f.Name]) -ne $f.Sha256 -or (Test-Path -LiteralPath $p)) {
            throw "Managed DLL missing; repair requires the matching release: $($f.Name)"
        }
    }
}
foreach ($name in $source.Keys) {
    Assert-S3PlainPath $source[$name]
    if (-not (Get-S3PeIdentity $source[$name]).IsX64) { throw "Invalid package DLL: $name" }
}
$paths = @($dest.Values) + @($manifest,$policy)
if ($m) { foreach ($f in $m.Files) { if ($f.BackupRelativePath) { $paths += (Join-Path $mods $f.BackupRelativePath) } } }
$transaction = Join-Path $RecoveryRoot ((Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N'))
Assert-S3PlainPath $transaction
New-Item -ItemType Directory -Path $transaction -Force | Out-Null
$snapshot = @()
$i = 0
foreach ($p in $paths) {
    Assert-S3PlainPath $p
    $exists = Test-Path -LiteralPath $p -PathType Leaf
    if ((Test-Path -LiteralPath $p) -and -not $exists) { throw "Expected a regular file: $p" }
    $copy = Join-Path $transaction "$i.bak"
    $h = $null
    if ($exists) {
        $h = Hash $p
        Copy-Item -LiteralPath $p -Destination $copy
        if ((Hash $copy) -ne $h) { throw 'Snapshot verification failed.' }
    }
    $snapshot += [pscustomobject]@{Path=$p; Existed=[bool]$exists; Backup=$copy; Hash=$h}
    $i++
}
$snapshot | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $transaction 'snapshot.json') -Encoding UTF8
function Replace-File([string]$From,[string]$To) {
    Assert-S3PlainPath $To
    New-Item -ItemType Directory -Path (Split-Path -Parent $To) -Force | Out-Null
    $tmp = "$To.s3-$([guid]::NewGuid().ToString('N')).tmp"
    try {
        Copy-Item -LiteralPath $From -Destination $tmp
        if ((Hash $tmp) -ne (Hash $From)) { throw 'Copy verification failed.' }
        if (Test-Path -LiteralPath $To -PathType Leaf) {
            # Windows PowerShell 5.1 marshals a null string as an empty path.
            # Use a unique real backup path for the atomic replacement instead.
            $swapBackup = "$To.s3-$([guid]::NewGuid().ToString('N')).swap.bak"
            Assert-S3PlainPath $swapBackup
            [IO.File]::Replace($tmp,$To,$swapBackup)
            Remove-Item -LiteralPath $swapBackup
        } else { [IO.File]::Move($tmp,$To) }
    } finally { if (Test-Path -LiteralPath $tmp -PathType Leaf) { Remove-Item -LiteralPath $tmp } }
}
function Set-Mask([int]$mask) {
    $bits = [ordered]@{Player=1;WorldClock=2;Wallet=4;GodMode=8;Ammo=16;Wanted=32;Weapons=64}
    $groups = @($bits.Keys | Where-Object { ($mask -band $bits[$_]) -ne 0 })
    $script = Join-Path $PackageRoot 'scripts/Set-S3Mode.ps1'
    # Reuse the shipped policy generator and validation, without its
    # PowerShell 5.1 File.Replace(null) path. Commit using our verified helper.
    if ($groups.Count) { $generated = & $script -Runtime VIctory -Mode Full -Feature $groups -FrameGenerationDisabled -TraceDx -DryRun }
    else { $generated = & $script -Runtime VIctory -Mode Overlay -FrameGenerationDisabled -TraceDx -DryRun }
    if ($generated -isnot [string] -or $generated -notmatch "(?m)^feature_mask=$mask\s*$") { throw 'Generated policy failed validation.' }
    $newPolicy = Join-Path $transaction 'new-policy.ini'
    [IO.File]::WriteAllText($newPolicy,$generated,[Text.UTF8Encoding]::new($false))
    Replace-File $newPolicy $policy
    if ((Hash $policy) -ne (Hash $newPolicy)) { throw 'Policy replacement verification failed.' }
}
try {
    Assert-S3GameStopped
    # Recheck snapshot before mutation.
    foreach ($s in $snapshot) {
        if ($s.Existed) { if (-not (Test-Path -LiteralPath $s.Path -PathType Leaf) -or (Hash $s.Path) -ne $s.Hash) { throw 'File changed during preflight.' } }
        elseif (Test-Path -LiteralPath $s.Path) { throw 'File appeared during preflight.' }
    }
} catch { throw }
try {
    switch ($Action) {
        'Install' {
            if (Test-Path -LiteralPath $policy -PathType Leaf) { Remove-Item -LiteralPath $policy }
            & (Join-Path $PackageRoot 'install.ps1') -Runtime VIctory
            Set-Mask $FeatureMask
        }
        'Update' {
            & (Join-Path $PackageRoot 'uninstall.ps1') -Runtime VIctory -DryRun
            foreach ($f in $m.Files) {
                Replace-File $source[$f.Name] $dest[$f.Name]
                $f.Sha256 = Hash $source[$f.Name]
            }
            $m.InstalledAt = [DateTimeOffset]::Now.ToString('o')
            $new = Join-Path $transaction 'new-manifest.json'
            $m | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $new -Encoding UTF8
            Replace-File $new $manifest
            Set-Mask $FeatureMask
        }
        'Repair' {
            foreach ($f in $m.Files) {
                if (-not (Test-Path -LiteralPath $dest[$f.Name] -PathType Leaf)) {
                    Replace-File $source[$f.Name] $dest[$f.Name]
                }
            }
            & (Join-Path $PackageRoot 'uninstall.ps1') -Runtime VIctory -DryRun
        }
        'Uninstall' {
            & (Join-Path $PackageRoot 'uninstall.ps1') -Runtime VIctory
            if (Test-Path -LiteralPath $policy -PathType Leaf) { Remove-Item -LiteralPath $policy }
        }
        'Configure' { Set-Mask $FeatureMask }
        'Reset' { Set-Mask 2 }
    }
    if ($Action -ne 'Uninstall') {
        $after = Read-Managed
        foreach ($f in $after.Files) {
            if ((Hash $dest[$f.Name]) -ne $f.Sha256) { throw 'Post-operation hash mismatch.' }
        }
    } elseif (Test-Path -LiteralPath $manifest) { throw 'Uninstall did not remove the manifest.' }
    Write-Host "Completed: $Action. Recovery snapshot: $transaction"
} catch {
    $failure = $_
    # Never recursively delete a folder. Restore exactly the snapshotted regular files.
    try {
        Assert-S3GameStopped
        foreach ($s in $snapshot) {
            Assert-S3PlainPath $s.Path
            if ($s.Existed) {
                if ((Hash $s.Backup) -ne $s.Hash) { throw 'Recovery snapshot hash mismatch.' }
                Replace-File $s.Backup $s.Path
            } elseif (Test-Path -LiteralPath $s.Path -PathType Leaf) {
                Remove-Item -LiteralPath $s.Path
            }
        }
        Write-Warning "Operation rolled back. Recovery snapshot: $transaction"
    } catch { Write-Warning "Automatic rollback incomplete. Keep recovery snapshot: $transaction. $($_.Exception.Message)" }
    throw $failure
}
