[CmdletBinding()]
param(
    [ValidateSet('Safe','Probe','Overlay','Gameplay','Full')][string]$Mode = 'Safe',
    [ValidateSet('Player','WorldClock','Wallet','GodMode','Ammo','Wanted','Weapons')][string[]]$Feature = @(),
    [ValidateRange(10,1000)][int]$PollIntervalMilliseconds = 100,
    [switch]$FrameGenerationDisabled,
    [switch]$TraceDx,
    [switch]$Dred,
    [ValidateSet('Auto','VIctory','Darner')][string]$Runtime = 'Auto',
    [string]$ModsDirectory,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'Detect-Environment.ps1')
Assert-S3GameStopped
$mods = Resolve-S3ModsDirectory -Runtime $Runtime -ModsDirectory $ModsDirectory
$plugin = Join-Path $mods 'gta6-mod-sdk'
$path = Join-Path $plugin 's3-runtime.ini'
Assert-S3PlainPath $path
if (-not (Test-Path -LiteralPath (Join-Path $plugin 'S3.dll') -PathType Leaf)) { throw 'S3.dll is not installed at this destination.' }
if (-not (Test-Path -LiteralPath (Join-Path $mods 'gta6-mod-sdk.dll') -PathType Leaf)) { throw 'SDK host is not installed at this destination.' }
$bits = @{ Player=1; WorldClock=2; Wallet=4; GodMode=8; Ammo=16; Wanted=32; Weapons=64 }
$mask = 0
foreach ($name in $Feature) { $mask = $mask -bor $bits[$name] }
if ($Mode -eq 'Gameplay') { throw 'GAMEPLAY_ONLY is deliberately disabled in this diagnostic build. Use Safe, Probe, or Overlay.' }
if ($Mode -in @('Overlay','Full') -and -not $FrameGenerationDisabled) { throw 'Turn off Frame Generation in the runtime first and pass -FrameGenerationDisabled to confirm.' }
if ($Mode -notin @('Overlay','Full') -and $FrameGenerationDisabled) { throw '-FrameGenerationDisabled is only used with Overlay or Full.' }
if ($Mode -eq 'Full' -and $mask -eq 0) { throw 'Full requires explicit -Feature values.' }
if ($Mode -ne 'Full' -and $mask -ne 0) { throw '-Feature is allowed only with -Mode Full in this stage.' }
$content = "# S3 0.1.3 selective gameplay stage - read once at runtime startup; offline story only.`nmode=$($Mode.ToLowerInvariant())`npoll_interval_ms=$PollIntervalMilliseconds`ntrace_dx=$([int]$TraceDx.IsPresent)`ndred=$([int]$Dred.IsPresent)`nfeature_mask=$mask`nframegen_off=$([int]$FrameGenerationDisabled.IsPresent)`n"
if ($DryRun) {
    Write-Output $content
    Write-Host "Dry run: would update $path; no files changed."
    return
}
$temporary = Join-Path $plugin ('s3-runtime-' + [guid]::NewGuid().ToString('N') + '.tmp')
Assert-S3PlainPath $temporary
try {
    [IO.File]::WriteAllText($temporary, $content, [Text.UTF8Encoding]::new($false))
    # File.Replace keeps the old file intact if replacement fails. Same-volume rename
    # is atomic when the destination does not yet exist.
    Assert-S3PlainPath $path
    if (Test-Path -LiteralPath $path -PathType Leaf) { [IO.File]::Replace($temporary, $path, $null) }
    else { [IO.File]::Move($temporary, $path) }
} finally {
    if (Test-Path -LiteralPath $temporary -PathType Leaf) { Remove-Item -LiteralPath $temporary }
}
if ((Get-Content -LiteralPath $path -Raw) -ne $content) { throw 'Runtime policy verification failed.' }
Write-Host "S3 policy saved: $Mode; feature_mask=$mask; poll interval=$PollIntervalMilliseconds ms. Restart the runtime to apply."
