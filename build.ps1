[CmdletBinding()]
param([string]$BuildDirectory, [string]$CMake, [switch]$SkipTests)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = $PSScriptRoot
& (Join-Path $root 'scripts/Get-Fonts.ps1')
if (-not $BuildDirectory) { $BuildDirectory = Join-Path $root 'build' }
if (-not $CMake) {
    $command = Get-Command cmake -ErrorAction SilentlyContinue
    if ($command) { $CMake = $command.Source }
}
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = $null
if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -ne 0) { throw 'Visual Studio discovery failed.' }
}
if (-not $CMake -and $vs) {
    $bundled = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
    if (Test-Path -LiteralPath $bundled -PathType Leaf) { $CMake = $bundled }
}
if (-not $CMake) {
    $installed = Join-Path $env:ProgramFiles 'CMake/bin/cmake.exe'
    if (Test-Path -LiteralPath $installed -PathType Leaf) { $CMake = $installed }
}
if (-not $CMake) { throw 'CMake 3.24+ is required (PATH, standalone install, or Visual Studio bundled CMake).' }
$argsConfigure = @('-S', $root, '-B', $BuildDirectory, '-A', 'x64', '-DBUILD_TESTING=ON')
if ($vs) { $argsConfigure += ('-DCMAKE_GENERATOR_INSTANCE=' + $vs) }
& $CMake @argsConfigure
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }
& $CMake --build $BuildDirectory --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Release x64 build failed ($LASTEXITCODE)." }
if (-not $SkipTests) {
    $ctest = Join-Path (Split-Path -Parent $CMake) 'ctest.exe'
    if (-not (Test-Path -LiteralPath $ctest -PathType Leaf)) {
        $testCommand = Get-Command ctest -ErrorAction SilentlyContinue
        if (-not $testCommand) { throw 'CTest not found alongside CMake or on PATH.' }
        $ctest = $testCommand.Source
    }
    & $ctest --test-dir $BuildDirectory -C Release --output-on-failure --no-tests=error
    if ($LASTEXITCODE -ne 0) { throw "CTest failed ($LASTEXITCODE)." }
}
foreach ($name in @('S3.dll', 'gta6-mod-sdk.dll')) {
    $output = Join-Path $root ('bin/Release/' + $name)
    if (-not (Test-Path -LiteralPath $output -PathType Leaf)) { throw "Expected output missing: $output" }
    Get-FileHash -LiteralPath $output -Algorithm SHA256
}
Write-Host 'Release x64 complete. No game installation was performed.'
