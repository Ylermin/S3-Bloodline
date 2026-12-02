[CmdletBinding()]
param(
    [string[]]$SearchRoots = @(),
    [switch]$Json
)

Set-StrictMode -Version Latest

function Get-S3CanonicalPath {
    param([Parameter(Mandatory)][string]$Path)
    return [IO.Path]::GetFullPath($Path).TrimEnd([IO.Path]::DirectorySeparatorChar)
}

function Assert-S3PlainPath {
    param([Parameter(Mandatory)][string]$Path)
    $itemPath = Get-S3CanonicalPath $Path
    while ($itemPath) {
        if (Test-Path -LiteralPath $itemPath) {
            $item = Get-Item -LiteralPath $itemPath -Force -ErrorAction Stop
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Reparse point refused for installation: $itemPath"
            }
        }
        $parent = Split-Path -Parent $itemPath
        if ($parent -eq $itemPath) { break }
        $itemPath = $parent
    }
}

function Get-S3PeIdentity {
    param([Parameter(Mandatory)][string]$Path)
    $stream = $null
    $reader = $null
    try {
        $stream = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        $reader = [IO.BinaryReader]::new($stream)
        if ($stream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) { throw 'Invalid DOS header' }
        $stream.Position = 0x3C
        $pe = $reader.ReadInt32()
        if ($pe -lt 64 -or $pe -gt ($stream.Length - 88)) { throw 'Invalid PE offset' }
        $stream.Position = $pe
        if ($reader.ReadUInt32() -ne 0x4550) { throw 'Invalid PE signature' }
        $machine = $reader.ReadUInt16()
        $stream.Position = $pe + 8
        $timestamp = $reader.ReadUInt32()
        $stream.Position = $pe + 20
        $optionalSize = $reader.ReadUInt16()
        if ($optionalSize -lt 64 -or ($pe + 24 + $optionalSize) -gt $stream.Length) { throw 'Truncated optional header' }
        $stream.Position = $pe + 24
        $magic = $reader.ReadUInt16()
        $stream.Position = $pe + 80
        $imageSize = $reader.ReadUInt32()
        return [pscustomobject]@{
            Path = Get-S3CanonicalPath $Path
            ValidPE = $true
            Machine = ('{0:X4}' -f $machine)
            Timestamp = ('{0:X8}' -f $timestamp)
            ImageSize = ('{0:X8}' -f $imageSize)
            IsX64 = ($machine -eq 0x8664 -and $magic -eq 0x20B)
            SupportedTitle = ($machine -eq 0x8664 -and $magic -eq 0x20B -and $timestamp -eq 0x6AF783D4 -and $imageSize -eq 0x0B06D000)
            Error = $null
        }
    } catch {
        return [pscustomobject]@{ Path = $Path; ValidPE = $false; Machine = $null; Timestamp = $null; ImageSize = $null; IsX64 = $false; SupportedTitle = $false; Error = $_.Exception.Message }
    } finally {
        if ($reader) { $reader.Dispose() } elseif ($stream) { $stream.Dispose() }
    }
}

function Get-S3RuntimeCandidates {
    foreach ($runtime in @('Darner', 'VIctory')) {
        $base = Join-Path $env:LOCALAPPDATA $runtime.ToLowerInvariant()
        $homeOverride = [Environment]::GetEnvironmentVariable('VICTORY_HOME')
        if ($runtime -eq 'VIctory' -and $homeOverride) { $base = Get-S3CanonicalPath $homeOverride }
        $mods = Join-Path $base 'mods'
        $hostPath = Join-Path $mods 'gta6-mod-sdk.dll'
        $logPath = Join-Path $mods 'gta6-mod-sdk/gta6-mod-sdk.log'
        $hasLog = Test-Path -LiteralPath $logPath -PathType Leaf
        $hasHost = Test-Path -LiteralPath $hostPath -PathType Leaf
        [pscustomobject]@{
            Runtime = $runtime
            BaseDirectory = $base
            RuntimeDirectoryExists = (Test-Path -LiteralPath $base -PathType Container)
            ModsDirectory = $mods
            DirectoryExists = (Test-Path -LiteralPath $mods -PathType Container)
            HostExists = $hasHost
            HostLogExists = $hasLog
            LoaderSupport = $(if ($hasLog) { 'PreviousSDKLogOnly' } else { 'Unknown' })
            Evidence = $(if ($hasLog) { $logPath } elseif ($hasHost) { 'SDK file exists; does not prove that the runtime loads it.' } else { 'No native loader evidence found.' })
        }
    }
}

function Get-S3RunningGames {
    @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $_.ProcessName -match '^(victory|darner)([-_.].*)?$'
    } | Select-Object Id, ProcessName)
}

function Assert-S3GameStopped {
    $running = @(Get-S3RunningGames)
    if ($running.Count) {
        throw ('Close VIctory/Darner before changing DLLs. Detected: ' + (($running | ForEach-Object { "$($_.ProcessName) ($($_.Id))" }) -join ', '))
    }
}

function Resolve-S3ModsDirectory {
    param([ValidateSet('Auto','VIctory','Darner')][string]$Runtime = 'Auto', [string]$ModsDirectory)
    if ($ModsDirectory) {
        $selected = Get-S3CanonicalPath $ModsDirectory
    } elseif ($Runtime -ne 'Auto') {
        $candidate = Get-S3RuntimeCandidates | Where-Object Runtime -eq $Runtime
        $selected = Get-S3CanonicalPath $candidate.ModsDirectory
    } else {
        $candidates = @(Get-S3RuntimeCandidates | Where-Object DirectoryExists)
        if ($candidates.Count -eq 0) {
            $candidates = @(Get-S3RuntimeCandidates | Where-Object RuntimeDirectoryExists)
        }
        if ($candidates.Count -ne 1) {
            throw 'Auto requires one unambiguous Darner/VIctory mods or runtime data directory. Use -Runtime or -ModsDirectory to select the native loader destination explicitly.'
        }
        $selected = Get-S3CanonicalPath $candidates[0].ModsDirectory
    }
    Assert-S3PlainPath $selected
    $driveRoot = [IO.Path]::GetPathRoot($selected).TrimEnd([IO.Path]::DirectorySeparatorChar)
    if ($selected -eq $driveRoot) { throw 'A filesystem root cannot be the mods directory.' }
    return $selected
}

function Get-S3EnvironmentReport {
    param([string[]]$Roots = @())
    $candidates = @(Get-S3RuntimeCandidates)
    $scanRoots = @($Roots) + @($candidates | ForEach-Object BaseDirectory)
    $files = @()
    foreach ($rootPath in ($scanRoots | Select-Object -Unique)) {
        if (-not (Test-Path -LiteralPath $rootPath)) { continue }
        $rootItem = Get-Item -LiteralPath $rootPath -ErrorAction SilentlyContinue
        if (-not $rootItem.PSIsContainer) {
            $files += $rootItem
            continue
        }
        # Bounded by explicit roots; never scan all disks or download title files.
        $files += @(Get-ChildItem -LiteralPath $rootPath -File -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match '^(victory-image-|darner-image-).*\.dll$|^game_scarlett_master\.exe$|^(victory|darner)\.exe$' })
    }
    $images = @($files | Sort-Object FullName -Unique | ForEach-Object { Get-S3PeIdentity $_.FullName })
    [pscustomobject]@{
        GeneratedAt = [DateTimeOffset]::Now.ToString('o')
        Runtimes = $candidates
        Images = $images
        RunningGames = @(Get-S3RunningGames)
        Note = 'A cached compatible title does not prove which runtime will launch it. Native mod loader support is not inferred from executable names or file dates. S3 rechecks the mapped title at runtime.'
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    $report = Get-S3EnvironmentReport -Roots $SearchRoots
    if ($Json) { $report | ConvertTo-Json -Depth 6 } else {
        $report.Runtimes | Format-Table Runtime, DirectoryExists, HostExists, LoaderSupport, ModsDirectory -AutoSize
        $report.Images | Format-Table Path, Machine, Timestamp, ImageSize, SupportedTitle -AutoSize
        $report.Note
    }
}
