# make-manifest.ps1 -- generate out\manifest.json for the in-app updater (V1.2).
#
# The manifest is what branding.ini's update/url points at
# (releases/latest/download/manifest.json). It must be published AFTER the setup
# exe is final -- the sha256 is of the exact bytes users will download.
#
# Run order:  build.ps1 -> make-installer.ps1 -> make-manifest.ps1 -> release.ps1
# Keep this file ASCII-only (PowerShell 5.1 parses BOM-less UTF-8 as ANSI).
param(
    [string]$Version = '',
    [string]$Notes = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

if (-not $Version) {
    $vh = Join-Path $root 'build\gen\v233\version.h'
    if (Test-Path $vh) {
        $m = Select-String -Path $vh -Pattern 'V233_VERSION_STRING "(.+?)"'
        if ($m) { $Version = $m.Matches[0].Groups[1].Value }
    }
}
if (-not $Version) { throw "cannot determine version (pass -Version)" }

$setup = Join-Path $root ("out\233View-$Version-setup.exe")
if (-not (Test-Path $setup)) { throw "setup exe not found: $setup (run tools\make-installer.ps1)" }

if (-not $Notes) {
    # First paragraph of the version's CHANGELOG section, if present
    $cl = Join-Path $root 'CHANGELOG.md'
    if (Test-Path $cl) {
        $text = [IO.File]::ReadAllText($cl, [Text.Encoding]::UTF8)
        $i = $text.IndexOf("## $Version")
        if ($i -ge 0) {
            $j = $text.IndexOf("`n## ", $i + 3)
            $section = if ($j -gt $i) { $text.Substring($i, $j - $i) } else { $text.Substring($i) }
            $Notes = ($section -split "`n" | Where-Object { $_ -notmatch '^#' -and $_.Trim() -ne '' } |
                      Select-Object -First 3) -join ' '
        }
    }
}
# Up to 2.1.7, the confirmation dialog printed a literal version placeholder.
# Keep the actual target visible to those clients before they install.
$Notes = ("233VIEW $Version" + "`n" + $Notes).Trim()

$hash = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()
$size = (Get-Item $setup).Length

# Hand-built JSON (ConvertTo-Json + non-ASCII has burned us before with the API,
# and here the notes are Chinese). Escape minimal JSON specials ourselves.
function JsonStr([string]$s) {
    $sb = New-Object System.Text.StringBuilder
    foreach ($ch in $s.ToCharArray()) {
        switch ($ch) {
            '"'  { [void]$sb.Append('\"') }
            '\'  { [void]$sb.Append('\\') }
            "`n" { [void]$sb.Append('\n') }
            "`r" { }
            "`t" { [void]$sb.Append('\t') }
            default { [void]$sb.Append($ch) }
        }
    }
    return $sb.ToString()
}

$json = @"
{
  "version": "$Version",
  "url": "233View-$Version-setup.exe",
  "sha256": "$hash",
  "size": $size,
  "notes": "$(JsonStr $Notes)"
}
"@
$out = Join-Path $root 'out\manifest.json'
[IO.File]::WriteAllText($out, $json, [Text.UTF8Encoding]::new($false))

Write-Output ("manifest   : " + $out)
Write-Output ("version    : " + $Version)
Write-Output ("sha256     : " + $hash)
Write-Output ("size       : " + $size)
