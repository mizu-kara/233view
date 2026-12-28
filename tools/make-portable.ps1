# make-portable.ps1 -- stage dist\ into a portable zip with install/uninstall helpers.
#
# Output: out\233View-<version>-portable.zip
# Run tools\build.ps1 first. Keep this file ASCII-only (PowerShell 5.1 ANSI rule,
# see build.ps1 header).
#
# The zip layout is FLAT (no top folder): the user extracts into a folder of their
# choice, then double-clicks install.bat (optional, for Explorer thumbnails).
param(
    [string]$OutDir = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
if (-not (Test-Path (Join-Path $dist '233View.exe'))) {
    throw "dist\233View.exe not found - run tools\build.ps1 first"
}

# required artifacts sanity check (each missing one degrades a feature silently)
$required = @('233View.exe', '233View.Thumb.dll', '233Render.exe', 'pdfium.dll',
              'branding.ini', 'wiki\index.html', 'decoders\v233_decoder_psd.dll')
foreach ($r in $required) {
    if (-not (Test-Path (Join-Path $dist $r))) {
        throw ("Missing portable file: " + $r)
    }
}

# read version from the generated version.h (single truth)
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

$stage = Join-Path $env:TEMP ("233view-portable-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $stage | Out-Null
try {
    # Index data is machine-local and is regenerated during registration.
    Get-ChildItem -LiteralPath $dist | Where-Object { $_.Name -notlike 'package-logos.sha256*' } |
        ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $stage -Recurse -Force }

    # helpers shipped inside the zip
    Copy-Item (Join-Path $root 'tools\register-thumb.ps1') $stage -Force
    Copy-Item (Join-Path $root 'tools\index-package-logos.ps1') $stage -Force
    Copy-Item (Join-Path $root 'tools\clear-thumb-cache.ps1') $stage -Force
    Copy-Item (Join-Path $root 'tools\register-icon-index-task.ps1') $stage -Force
    # cmd.exe is happiest with CRLF files; normalize on the staged copy so the
    # repository can keep its normal line endings.
    foreach ($bat in @('install.bat', 'uninstall.bat')) {
        $text = [IO.File]::ReadAllText((Join-Path $root ('tools\portable\' + $bat)))
        $text = $text.Replace("`r`n", "`n").Replace("`r", "`n").Replace("`n", "`r`n")
        [IO.File]::WriteAllText((Join-Path $stage $bat), $text, [Text.Encoding]::ASCII)
    }
    Set-Content -LiteralPath (Join-Path $stage 'version.txt') -Value "Build=$build`r`nVersion=$version" -Encoding ascii

    if (-not $OutDir) { $OutDir = Join-Path $root 'out' }
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $zip = Join-Path $OutDir ("233View-" + $version + "-portable.zip")
    if (Test-Path $zip) { Remove-Item $zip -Force }
    # Both Compress-Archive (PS 5.1) and .NET Framework ZipFile write '\' entry
    # separators -- non-Windows extractors then create files literally named
    # wiki\index.html. Build the archive entry by entry with forced '/' names.
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $fs = [System.IO.File]::Open($zip, [System.IO.FileMode]::Create)
    $za = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        Get-ChildItem $stage -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $za, $_.FullName, $rel, [System.IO.Compression.CompressionLevel]::Optimal)
        }
    } finally {
        $za.Dispose()
        $fs.Dispose()
    }
    $mb = [math]::Round((Get-Item $zip).Length / 1MB, 1)
    $files = (Get-ChildItem $stage -Recurse -File | Measure-Object).Count
    Write-Output ("portable  : " + $zip + "  (" + $mb + " MB, " + $files + " files, v" + $version + ")")
} finally {
    $resolved = (Resolve-Path -LiteralPath $stage).Path
    if ((Split-Path $resolved -Parent) -eq (Resolve-Path -LiteralPath $env:TEMP).Path.TrimEnd('\') -and
        (Split-Path $resolved -Leaf) -match '^233view-portable-[a-f0-9]{8}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
    }
}
