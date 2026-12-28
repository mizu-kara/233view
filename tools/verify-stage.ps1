# Compare the exact runtime inputs with the tree used by both packagers.
param([string]$BuildDir = '', [string]$DistDir = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$BuildDir) { $BuildDir = Join-Path $root 'build' }
if (!$DistDir) { $DistDir = Join-Path $root 'dist' }
$files = @('233View.exe','233Render.exe','233View.Mcp.exe','233View.Thumb.dll','pdfium.dll')
$plugins = @(Get-ChildItem -LiteralPath (Join-Path $BuildDir 'decoders') -File -Filter '*.dll' | ForEach-Object { $_.Name })
foreach ($format in 'pdf','psd','scene3d','svg') {
    if ("v233_decoder_$format.dll" -notin $plugins) { throw "Missing decoder: $format" }
}
foreach ($dll in Get-ChildItem -LiteralPath (Join-Path $DistDir 'decoders') -File -Filter '*.dll') {
    if ($dll.Name -notin $plugins) { throw "Unexpected staged decoder: $($dll.Name)" }
}
foreach ($name in $plugins) { $files += "decoders\$name" }
foreach ($name in $files) {
    $source = Get-FileHash -LiteralPath (Join-Path $BuildDir $name) -Algorithm SHA256
    $staged = Get-FileHash -LiteralPath (Join-Path $DistDir $name) -Algorithm SHA256
    if ($source.Hash -ne $staged.Hash) { throw "Stale staged file: $name" }
}
foreach ($name in 'Qt6Core.dll','Qt6Gui.dll','Qt6Widgets.dll','Qt6Network.dll','Qt6Svg.dll','Qt6Concurrent.dll','platforms\qwindows.dll','imageformats\qsvg.dll','imageformats\qjpeg.dll','imageformats\qgif.dll','imageformats\qwebp.dll',
                  'branding.ini','wiki\index.html','LICENSE','licenses\lgpl-3.0.txt','licenses\pdfium-LICENSE.txt',
                  'msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll') {
    if (!(Test-Path -LiteralPath (Join-Path $DistDir $name) -PathType Leaf)) { throw "Missing runtime: $name" }
}
Write-Output "Verified $($files.Count) staged binaries and required Qt runtime."
