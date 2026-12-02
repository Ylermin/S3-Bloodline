$ErrorActionPreference = 'Stop'
$assets = Join-Path (Split-Path -Parent $PSScriptRoot) 'assets'
$expected = @{ 'Inter-Regular.ttf' = '40D692FCE188E4471E2B3CBA937BE967878F631AD3EBBBDC D587687C7EBE0C82'.Replace(' ',''); 'Inter-SemiBold.ttf' = '78A843FADE9D4612A5567302FB595B56976EB5FCEBF4FEA5A5912D638BAFCDE3' }
$valid = $true
foreach ($name in $expected.Keys) {
    $path = Join-Path $assets $name
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { $valid = $false }
    elseif ((Get-FileHash -LiteralPath $path).Hash -ne $expected[$name]) { throw "Unexpected font hash: $path" }
}
if ($valid) { return }
$temp = Join-Path ([IO.Path]::GetTempPath()) ('S3-fonts-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
try {
    $archive = Join-Path $temp 'Inter.zip'
    Invoke-WebRequest -Uri 'https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip' -OutFile $archive
    if ((Get-FileHash -LiteralPath $archive).Hash -ne '9883FDD4A49D4FB66BD8177BA6625EF9A64AA45899767DDE3D36AA425756B11E') { throw 'Inter archive hash mismatch' }
    Expand-Archive -LiteralPath $archive -DestinationPath (Join-Path $temp 'extracted')
    foreach ($name in $expected.Keys) {
        $matches = @(Get-ChildItem (Join-Path $temp 'extracted') -Recurse -File -Filter $name | Where-Object { (Get-FileHash -LiteralPath $_.FullName).Hash -eq $expected[$name] })
        if ($matches.Count -lt 1) { throw "Expected Inter font missing: $name" }
        Copy-Item -LiteralPath $matches[0].FullName -Destination (Join-Path $assets $name)
    }
} finally { Remove-Item -LiteralPath $temp -Recurse -Force }
