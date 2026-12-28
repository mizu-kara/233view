# build.ps1 -- one-shot build for 233View
#
# Two toolchain gotchas baked into this script:
#   1. Use UTF-8 for CMake detection and Ninja /showIncludes. VSLANG alone
#      cannot select English on systems with only a Chinese language pack.
#   2. Keep this file ASCII-only. Windows PowerShell 5.1 reads BOM-less UTF-8 as ANSI,
#      so non-ASCII comments can corrupt the script structure.
param(
    [string]$QtDir = 'F:\tools\Qt\6.8.3\msvc2022_64',
    [string]$BuildDir = '',
    [string]$Config = 'Release',
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

# this script lives in tools\; the project root is its parent
$root = Split-Path -Parent $PSScriptRoot
if (-not $root) { throw "cannot resolve script root" }
if (-not (Test-Path (Join-Path $root 'CMakeLists.txt'))) {
    throw "CMakeLists.txt not found under $root"
}
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build' }

# Version changes do NOT trigger a rebuild of the sources that consume version.h:
# configure_file rewrites the header AFTER the objects are compiled, so the exe
# keeps reporting the OLD version while its VERSIONINFO resource (rebuilt every
# time) shows the new one. That shipped a "1.2.0" installer whose log said 1.1.0.
# Compare against the version recorded at the end of the previous build and force
# a clean rebuild when it changed.
$versionMarker = Join-Path $BuildDir '.v233-version'
$projectVersion = ''
$cmakeText = [IO.File]::ReadAllText((Join-Path $root 'CMakeLists.txt'))
$mv = [regex]::Match($cmakeText, 'project\(233View\s+VERSION\s+([0-9.]+)')
if ($mv.Success) { $projectVersion = $mv.Groups[1].Value }
$lastVersion = if (Test-Path $versionMarker) { (Get-Content $versionMarker -Raw).Trim() } else { '' }
if ($projectVersion -and $lastVersion -and $projectVersion -ne $lastVersion) {
    Write-Output ("version changed " + $lastVersion + " -> " + $projectVersion + ": forcing clean rebuild")
    $Clean = $true
}

$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "MSVC x64 environment not found: $vcvars" }
if (-not (Test-Path $QtDir)) { throw "Qt not found: $QtDir" }

# Only clean targets known to the build system. Never recursively delete a caller's directory.
$cleanFlag = if ($Clean) { ' --clean-first' } else { '' }

$cmd = 'set "VSLANG=1033" && ' +
       'call "' + $vcvars + '" >nul && chcp 65001 >nul && ' +
       'cmake -S "' + $root + '" -B "' + $BuildDir + '" -G Ninja ' +
       '-DCMAKE_BUILD_TYPE=' + $Config + ' ' +
       '-DV233_BUILD_APP=ON ' +
       '-DCMAKE_PREFIX_PATH="' + $QtDir + '" && ' +
       'cmake --build "' + $BuildDir + '"' + $cleanFlag

Write-Output "building..."
$output = cmd /c $cmd 2>&1 | Out-String
$output -split "`r?`n" | Where-Object { $_ -match '\berror\b|Linking|FAILED|: [A-Z]+[0-9]{4}:' } | ForEach-Object { $_.Trim() }

if ($LASTEXITCODE -ne 0) { throw "build failed (exit $LASTEXITCODE)" }

# A misdetected /showIncludes prefix silently leaves Ninja with zero dependencies.
$deps = & ninja -C $BuildDir -t deps 'CMakeFiles/233View.dir/src/app/main.cpp.obj'
if ($LASTEXITCODE -ne 0 -or !($deps -match 'gen[/\\]v233[/\\]version\.h$')) {
    throw 'Ninja missed version.h. Reconfigure in a fresh build directory with UTF-8.'
}

# stage the Qt runtime next to the exe so dist\ is directly runnable
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $dist | Out-Null
# Locked or missing files must fail staging. Leave all running processes alone.
function Copy-RequiredFile([string]$From, [string]$To) {
    Copy-Item -LiteralPath $From -Destination $To -Force -ErrorAction Stop
}
Copy-RequiredFile (Join-Path $BuildDir '233View.exe') $dist
Copy-RequiredFile (Join-Path $BuildDir '233View.Thumb.dll') $dist
Copy-RequiredFile (Join-Path $BuildDir 'psd_dump.exe') $dist
Copy-RequiredFile (Join-Path $BuildDir 'pdf_probe.exe') $dist
Copy-RequiredFile (Join-Path $BuildDir 'decoder_probe.exe') $dist
# MCP 只读服务（V1.1）：AI 客户端 spawn 它，stdio JSON-RPC
Copy-RequiredFile (Join-Path $BuildDir '233View.Mcp.exe') $dist

# offscreen renderer for SVG (the thumbnail DLL spawns it; Qt cannot go into dllhost)
$render = Join-Path $BuildDir '233Render.exe'
Copy-RequiredFile $render $dist

# offline wiki (Settings -> Wiki opens <exe>\wiki\index.html; no network)
$wikiSrc = Join-Path $root 'wiki'
if (Test-Path $wikiSrc) {
    $wikiDst = Join-Path $dist 'wiki'
    New-Item -ItemType Directory -Force -Path $wikiDst | Out-Null
    Copy-Item (Join-Path $wikiSrc '*') $wikiDst -Recurse -Force
    Write-Output ("wiki        : " + (Get-ChildItem $wikiDst -Filter '*.html').Count + " pages")
} else {
    Write-Output "WARN: wiki\ missing (Settings -> Wiki will show the missing-content state)"
}

# ---- third-party licenses -------------------------------------------------
# The About page's "view full licenses" button opens <exe>\licenses. Without this
# staging step that folder never existed and the button silently did nothing --
# while Lucide's ISC and Qt's LGPL both REQUIRE the notice to ship with binaries.
$licDst = Join-Path $dist 'licenses'
New-Item -ItemType Directory -Force -Path $licDst | Out-Null

# PDFium ships a whole directory of bundled third-party notices
$pdfLic = Join-Path $root 'third_party\pdfium\licenses'
if (Test-Path $pdfLic) {
    $pdfOut = Join-Path $licDst 'pdfium'
    New-Item -ItemType Directory -Force -Path $pdfOut | Out-Null
    Get-ChildItem $pdfLic -File | ForEach-Object { Copy-RequiredFile $_.FullName $pdfOut }
}
Copy-RequiredFile (Join-Path $root 'LICENSE') $dist
Copy-RequiredFile (Join-Path $root 'third_party\pdfium\LICENSE') (Join-Path $licDst 'pdfium-LICENSE.txt')
Copy-RequiredFile (Join-Path $root 'third_party\ufbx\LICENSE') (Join-Path $licDst 'ufbx.txt')
Copy-RequiredFile (Join-Path $root 'resources\icons\settings\LICENSE') (Join-Path $licDst 'lucide.txt')
Copy-RequiredFile (Join-Path $root 'resources\licenses\miniz.txt') $licDst
Copy-RequiredFile (Join-Path $root 'resources\licenses\cgltf.txt') $licDst
Copy-RequiredFile (Join-Path $root 'resources\licenses\lgpl-3.0.txt') (Join-Path $licDst 'lgpl-3.0.txt')
Copy-RequiredFile (Join-Path $root 'resources\licenses\gpl-3.0.txt') (Join-Path $licDst 'gpl-3.0.txt')

# 一份索引，说明每个组件是什么许可、全文在哪
$readme = @"
233VIEW third-party licenses
============================

Qt 6 (dynamic linking)          LGPL-3.0    lgpl-3.0.txt, gpl-3.0.txt
  Qt is used unmodified and dynamically linked; you may replace the Qt DLLs
  in this folder with your own compatible build. Sources: https://download.qt.io/
PDFium                          BSD-3-Clause  pdfium-LICENSE.txt (+ pdfium/)
  PDFium bundles further components; see the pdfium/ subfolder.
miniz                           public domain / MIT   miniz.txt
cgltf                           MIT          cgltf.txt
ufbx                            MIT          ufbx.txt
Lucide icons                    ISC / MIT    lucide.txt
233VIEW own code                MIT          see LICENSE in the install folder
"@
[IO.File]::WriteAllText((Join-Path $licDst 'README.txt'), $readme, [Text.UTF8Encoding]::new($false))

# branding.ini - distribution branding (about page values; edit per channel;
# missing file falls back to compiled defaults). Keep comments ASCII-only in
# this script: PowerShell 5.1 parses BOM-less UTF-8 as ANSI (see header).
Copy-RequiredFile (Join-Path $root 'resources\branding.ini') $dist
# CHANGELOG.md - opened by About page "View changelog"
Copy-RequiredFile (Join-Path $root 'CHANGELOG.md') $dist

# multi-size .ico for Explorer's file-type icon (DefaultIcon registration).
# Generated by tools\make-file-icons.ps1 from resources\icons\files\*.svg
$icoSrc = Join-Path $root 'resources\icons\files'
$icoDst = Join-Path $dist 'icons'
New-Item -ItemType Directory -Force -Path $icoDst | Out-Null
$icoCount = 0
if (Test-Path $icoSrc) {
    Get-ChildItem $icoSrc -Filter '*.ico' | ForEach-Object {
        Copy-RequiredFile $_.FullName $icoDst
        $icoCount++
    }
}
if ($icoCount -gt 0) {
    Write-Output ("file icons  : " + $icoCount)
} else {
    Write-Output "WARN: no .ico in resources\icons\files (run tools\make-file-icons.ps1)"
}

# CRT runtime, app-local deployment: dist must run on machines without VC++ redist.
# Prefer the toolset-matched Redist folder over System32 (System32 can be newer
# than the compiler and might mix CRT generations). docs/01 S7.
$crtRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC'
$redistDir = Get-ChildItem $crtRoot -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName 'x64\Microsoft.VC143.CRT') } |
    Sort-Object Name -Descending | Select-Object -First 1
if ($redistDir) {
    $crtSrc = Join-Path $redistDir.FullName 'x64\Microsoft.VC143.CRT'
    Get-ChildItem $crtSrc -Filter '*.dll' |
        Where-Object { $_.Name -notin @('concrt140.dll', 'vccorlib140.dll') } |
        ForEach-Object { Copy-RequiredFile $_.FullName $dist }
    Write-Output ("crt         : " + $redistDir.Name + " staged (app-local)")
} else {
    Write-Output "WARN: VC redist CRT folder not found; dist may not run on clean machines"
}

# decoder plugins: one DLL per format, loaded at runtime from decoders\
$decSrc = Join-Path $BuildDir 'decoders'
$decDst = Join-Path $dist 'decoders'
New-Item -ItemType Directory -Force -Path $decDst | Out-Null
if (Test-Path $decSrc) {
    Get-ChildItem $decSrc -Filter '*.dll' | ForEach-Object { Copy-RequiredFile $_.FullName $decDst }
    Write-Output ("decoders    : " + (Get-ChildItem $decDst -Filter '*.dll' |
        ForEach-Object { $_.BaseName }) -join ', ')
} else {
    Write-Output "WARN: no decoder plugins built (thumbnail formats will degrade to icons)"
}

# pdfium must sit next to the thumbnail DLL: the loader does not search the
# loading module's directory, so the DLL resolves it by explicit path
$pdfium = Join-Path $root 'third_party\pdfium\bin\pdfium.dll'
if (Test-Path $pdfium) { Copy-RequiredFile $pdfium $dist } else {
    Write-Output "WARN: pdfium.dll missing (PDF/AI thumbnails will be unavailable)"
}

# windeployqt writes harmless warnings (dxcompiler/dxil) to stderr; with
# ErrorActionPreference=Stop that would abort the script, so relax it around the calls.
$prevEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& (Join-Path $QtDir 'bin\windeployqt.exe') --release --no-translations `
    --no-system-d3d-compiler --no-opengl-sw --no-quick-import `
    (Join-Path $dist '233View.exe') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed for 233View' }
# the renderer needs the same Qt plugins (qsvg) as the viewer
if (Test-Path (Join-Path $dist '233Render.exe')) {
    & (Join-Path $QtDir 'bin\windeployqt.exe') --release --no-translations `
        --no-system-d3d-compiler --no-opengl-sw --no-quick-import `
        (Join-Path $dist '233Render.exe') 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed for 233Render' }
}
$ErrorActionPreference = $prevEap

# windeployqt has been seen to skip Qt6Concurrent (only reached through
# QtConcurrent::run), so make sure it is staged explicitly.
Copy-RequiredFile (Join-Path $QtDir 'bin\Qt6Concurrent.dll') $dist

& (Join-Path $PSScriptRoot 'verify-stage.ps1') -BuildDir $BuildDir
$size = (Get-ChildItem $dist -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
Write-Output ("done -> " + $dist + "  (" + [math]::Round($size, 1) + " MB)")

# Record the version this build actually produced, for the next-run comparison above.
if ($projectVersion) {
    [IO.File]::WriteAllText($versionMarker, $projectVersion, [Text.UTF8Encoding]::new($false))
}
