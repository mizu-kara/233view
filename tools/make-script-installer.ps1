# Build the zip-based installer (install.ps1 + uninstaller + portable payload).
# Keep this file ASCII-only for Windows PowerShell 5.1.
param(
    [Parameter(Mandatory = $true)][string]$PayloadZip,
    [string]$OutDir = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$version = ''
$build = ''
$vh = Join-Path $root 'build\gen\v233\version.h'
if (-not (Test-Path $vh)) { throw "version.h not found - run tools\build.ps1 first" }
$m = Select-String -Path $vh -Pattern 'V233_VERSION_STRING\s+"(.+?)"'
if ($m) { $version = $m.Matches[0].Groups[1].Value }
$m = Select-String -Path $vh -Pattern 'V233_BUILD_ID\s+"(.+?)"'
if ($m) { $build = $m.Matches[0].Groups[1].Value }
if (-not $version -or $version -eq '0.0.0') { throw "V233_VERSION_STRING missing from version.h" }
if (-not $build -or $build -eq '0') { throw "V233_BUILD_ID missing from version.h" }

$payloadFull = [IO.Path]::GetFullPath($PayloadZip)
if (-not (Test-Path -LiteralPath $payloadFull -PathType Leaf)) {
    throw "payload zip not found: $payloadFull"
}
if (-not $OutDir) { $OutDir = Join-Path $root ("release\233View-" + $version + "-" + $build) }
$outFull = [IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force -Path $outFull | Out-Null

$stage = Join-Path $env:TEMP ("233view-installer-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
$installerDir = Join-Path $stage 'Installer'
New-Item -ItemType Directory -Force -Path $installerDir | Out-Null
try {
    $src = Join-Path $root 'installer\iexpress'
    foreach ($pair in @(
        @('install.cmd', ("Install-233View-" + $version + ".cmd")),
        @('Uninstall-233View.cmd', 'Uninstall-233View.cmd'))) {
        $text = [IO.File]::ReadAllText((Join-Path $src $pair[0]))
        $text = $text.Replace("`r`n", "`n").Replace("`r", "`n").Replace("`n", "`r`n")
        [IO.File]::WriteAllText((Join-Path $installerDir $pair[1]), $text, [Text.Encoding]::ASCII)
    }
    foreach ($name in @('install.ps1', 'uninstall.ps1')) {
        Copy-Item -LiteralPath (Join-Path $src $name) -Destination (Join-Path $installerDir $name) -Force
    }
    Copy-Item -LiteralPath $payloadFull -Destination (Join-Path $installerDir 'payload.zip') -Force

    $zip = Join-Path $outFull ("233View-" + $version + "-Installer.zip")
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $fs = [System.IO.File]::Open($zip, [System.IO.FileMode]::Create)
    $za = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $za, $_.FullName, $rel, [System.IO.Compression.CompressionLevel]::Optimal)
        }
    } finally {
        $za.Dispose()
        $fs.Dispose()
    }
    Write-Output ("installer : " + $zip)
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}
