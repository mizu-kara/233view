# Generate the LightAH-only manifest for the checked-in setup binary.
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
$Notes = ("233VIEW LightAH $Version" + "`n" + $Notes).Trim()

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
  "channel": "LightAH",
  "url": "https://raw.githubusercontent.com/mizu-kara/233view/refs/heads/LightAH%E7%89%88%E6%9C%AC/LightAH/233View-LightAH-x64-setup.exe",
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
