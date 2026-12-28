# Build the normal release set from the already staged dist\ tree:
#   233View-<ver>-setup.exe, 233View-<ver>-portable.zip, manifest.json
# Keep this file ASCII-only for Windows PowerShell 5.1.
param(
    [string]$ReleaseDir = ''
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

$buildDir = Join-Path $root 'build'
$project = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
if ($project -notmatch ('project\(233View\s+VERSION\s+' + [regex]::Escape($version) + '\s')) {
    throw 'Configured version differs from project. Run tools/build.ps1 first.'
}
$pending = & ninja -C $buildDir -n
if ($LASTEXITCODE -ne 0 -or !($pending -match 'no work to do')) {
    throw 'Build is out of date. Run tools/build.ps1 before packaging.'
}
& (Join-Path $PSScriptRoot 'verify-stage.ps1') -BuildDir $buildDir
& ctest --test-dir $buildDir --output-on-failure --no-tests=error
if ($LASTEXITCODE -ne 0) { throw 'Tests failed. Packaging stopped.' }

if (-not $ReleaseDir) { $ReleaseDir = Join-Path $root ("release\233View-" + $version + "-" + $build) }
$releaseFull = [IO.Path]::GetFullPath($ReleaseDir)
New-Item -ItemType Directory -Force -Path $releaseFull | Out-Null

# The About page reads CHANGELOG.md from the app directory.
$dist = Join-Path $root 'dist'
Copy-Item -LiteralPath (Join-Path $root 'CHANGELOG.md') -Destination (Join-Path $dist 'CHANGELOG.md') -Force

& (Join-Path $PSScriptRoot 'make-portable.ps1') -OutDir $releaseFull
$portable = Join-Path $releaseFull ("233View-" + $version + "-portable.zip")
if (-not (Test-Path -LiteralPath $portable -PathType Leaf)) { throw "portable zip missing: $portable" }

& (Join-Path $PSScriptRoot 'make-installer.ps1') -OutDir $releaseFull
$setup = Join-Path $releaseFull ("233View-" + $version + "-setup.exe")
if (-not (Test-Path -LiteralPath $setup -PathType Leaf)) { throw "setup exe missing: $setup" }

# The in-app updater and release.ps1 consume out\<name>. Keep out\ in sync
# with the canonical release directory.
$outDir = Join-Path $root 'out'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
Copy-Item -LiteralPath $setup -Destination (Join-Path $outDir ("233View-" + $version + "-setup.exe")) -Force
Copy-Item -LiteralPath $portable -Destination (Join-Path $outDir ("233View-" + $version + "-portable.zip")) -Force
& (Join-Path $PSScriptRoot 'make-manifest.ps1') -Version $version
$manifestOut = Join-Path $outDir 'manifest.json'
$manifest = Join-Path $releaseFull 'manifest.json'
Copy-Item -LiteralPath $manifestOut -Destination $manifest -Force

$artifacts = @($setup, $portable)
$lines = foreach ($file in $artifacts) {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash
    $hash + "  " + (Split-Path -Leaf $file)
}
$sums = Join-Path $releaseFull 'SHA256SUMS.txt'
[IO.File]::WriteAllLines($sums, [string[]]$lines, [Text.Encoding]::ASCII)

$commit = ''
try { $commit = (& git -C $root rev-parse --short HEAD 2>$null) } catch { }
$dirty = ''
try { $dirty = (& git -C $root status --porcelain 2>$null | Select-Object -First 1) } catch { }
$info = @(
    "Version=$version",
    "Build=$build",
    ("SourceCommit=" + $commit),
    ("SourceTreeDirty=" + $(if ($dirty) { 'true' } else { 'false' })),
    ("BuiltAt=" + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss zzz')),
    ("PortableSHA256=" + (Get-FileHash -Algorithm SHA256 -LiteralPath $portable).Hash),
    ("SetupSHA256=" + (Get-FileHash -Algorithm SHA256 -LiteralPath $setup).Hash)
)
[IO.File]::WriteAllLines((Join-Path $releaseFull 'BUILD-INFO.txt'), [string[]]$info, [Text.Encoding]::ASCII)
Write-Output ("release   : " + $releaseFull)
