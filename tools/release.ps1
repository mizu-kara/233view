# LightAH local packaging only. No Git refs, releases or network writes.
param([Parameter(Mandatory=$true)][string]$RuntimeZip)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
$bin = Join-Path $root 'build'
$zip = (Resolve-Path -LiteralPath $RuntimeZip).Path
if ((Get-FileHash -LiteralPath $zip).Hash -ne '9C5F77BB77ECF9113D9E50848C8ABA32065255DFD806F06487C92C62636BDDEB') {
    throw 'Use the unmodified upstream 2.2.0 portable zip.'
}
if (Test-Path -LiteralPath $dist) { throw 'Use a clean staging directory. Archive dist before repackaging.' }
$version = (Get-Item -LiteralPath "$bin\233View.exe").VersionInfo
if ($version.ProductName -ne '233VIEW LightAH' -or $version.ProductVersion -notmatch '^\d+\.\d+\.\d+\.\d+$') {
    throw 'Unexpected viewer edition or version.'
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$runtime = Join-Path $root ('out\runtime-2.2.0-' + [guid]::NewGuid().ToString('N'))
if (!(Test-Path -LiteralPath $runtime)) { [IO.Compression.ZipFile]::ExtractToDirectory($zip,$runtime) }
$null = New-Item -ItemType Directory -Path $dist
foreach ($item in 'generic','iconengines','icons','imageformats','licenses','networkinformation','platforms','styles','tls') {
    Copy-Item -LiteralPath "$runtime\$item" -Destination $dist -Recurse
}
foreach ($license in 'miniz.txt','cgltf.txt') {
    Copy-Item -LiteralPath "$root\resources\licenses\$license" -Destination "$dist\licenses" -Force
}
Get-ChildItem -LiteralPath $runtime -File | Where-Object { $_.Name -match '^(Qt6|msvcp|vcruntime|pdfium).*\.dll$' } |
    Copy-Item -Destination $dist
foreach ($item in '233View.exe','233View.Thumb.dll','233Render.exe','233View.Mcp.exe','RefreshThumbs.exe','decoder_probe.exe','pdf_probe.exe','psd_dump.exe','decoders') {
    Copy-Item -LiteralPath "$bin\$item" -Destination $dist -Recurse
}
foreach ($item in 'LICENSE','CHANGELOG.md','wiki','resources\branding.ini','LightAH\README.md') {
    Copy-Item -LiteralPath "$root\$item" -Destination $dist -Recurse
}
& "$PSScriptRoot\make-release.ps1"
if ($LASTEXITCODE -ne 0) { throw 'Packaging failed.' }
$dir = Join-Path $root 'LightAH'
$package = "233View-" + $version.ProductVersion + "-setup.exe"
$manifest = Get-Content -LiteralPath "$root\out\manifest.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($manifest.channel -ne 'LightAH' -or $manifest.version -ne $version.ProductVersion -or
    $manifest.sha256 -ne (Get-FileHash -LiteralPath "$root\out\$package").Hash) { throw 'Invalid release metadata' }
Copy-Item -LiteralPath "$root\out\$package" -Destination "$dir\233View-LightAH-x64-setup.exe" -Force
Copy-Item -LiteralPath "$root\out\manifest.json" -Destination $dir -Force
Write-Output 'Prepared LightAH locally. Nothing uploaded.'
