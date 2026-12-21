# make-installer.ps1 -- build the Inno Setup installer from dist\.
#
# Needs Inno Setup 6 (ISCC.exe). It is NOT bundled and NOT installed by this
# script. One-time setup:  winget install -e --id JRSoftware.InnoSetup
# Output: out\233View-<ver>-setup.exe   (user-level, zero UAC)
# Keep this file ASCII-only (PowerShell 5.1 ANSI rule, see build.ps1 header).
param(
    [string]$OutDir = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
if (-not (Test-Path (Join-Path $dist '233View.exe'))) {
    throw "dist\233View.exe not found - run tools\build.ps1 first"
}

# locate ISCC
$iscc = @(
    'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
    'C:\Program Files\Inno Setup 6\ISCC.exe',
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) {
    $cmd = Get-Command iscc -ErrorAction SilentlyContinue
    if ($cmd) { $iscc = $cmd.Source }
}
if (-not $iscc) {
    Write-Output "Inno Setup 6 not found on this machine."
    Write-Output "One-time setup (needs admin/UAC):"
    Write-Output "  winget install -e --id JRSoftware.InnoSetup"
    Write-Output "Then re-run this script."
    exit 2
}

# version / build from the generated version.h (single truth)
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

if (-not $OutDir) { $OutDir = Join-Path $root 'out' }
$outFull = [IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force -Path $outFull | Out-Null

Write-Output ("installer  : v" + $version + " (build " + $build + ") via " + $iscc)
& $iscc "/DAppVersion=$version" "/DAppBuild=$build" ("/O" + $outFull) (Join-Path $root 'installer\233view.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed (exit $LASTEXITCODE)" }

$exe = Join-Path $outFull ("233View-" + $version + "-setup.exe")
if (Test-Path $exe) {
    $mb = [math]::Round((Get-Item $exe).Length / 1MB, 1)
    Write-Output ("done       : " + $exe + "  (" + $mb + " MB)")
} else {
    throw "setup exe not found after ISCC run"
}
