# release.ps1 -- create or update a GitHub Release and upload the artifacts.
#
# WHY THIS SCRIPT EXISTS: pushing Chinese text through the GitHub API with
# Invoke-RestMethod silently mangles it into '?' unless the JSON body is first
# converted to UTF-8 *bytes* and the content type carries charset=utf-8.
# The v1.0.0-alpha release notes shipped as "??????" because of exactly that.
# Always go through this script instead of hand-rolling Invoke-RestMethod.
#
# Keep this file ASCII-only (PowerShell 5.1 parses BOM-less UTF-8 as ANSI).
#
# Usage:
#   powershell tools\release.ps1                       # update existing tag from CHANGELOG
#   powershell tools\release.ps1 -NotesFile notes.md   # custom release notes (UTF-8 file)
#   powershell tools\release.ps1 -Tag v1.0.0 -Final    # create tag, not a prerelease
param(
    [string]$Tag = '',
    [string]$NotesFile = '',
    [switch]$Final,
    [switch]$SkipUpload
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

# --- version from the generated version.h (single truth) -------------------
$version = '0.0.0'
$vh = Join-Path $root 'build\gen\v233\version.h'
if (Test-Path $vh) {
    $m = Select-String -Path $vh -Pattern 'V233_VERSION_STRING "(.+?)"'
    if ($m) { $version = $m.Matches[0].Groups[1].Value }
}
if (-not $Tag) {
    if ($Final) { $Tag = "v$version" } else { $Tag = "v$version-alpha" }
}

# --- release notes --------------------------------------------------------
$notes = ''
if ($NotesFile) {
    if (-not (Test-Path $NotesFile)) { throw "notes file not found: $NotesFile" }
    $notes = [IO.File]::ReadAllText($NotesFile, [Text.Encoding]::UTF8)
} else {
    $cl = Join-Path $root 'CHANGELOG.md'
    if (Test-Path $cl) { $notes = [IO.File]::ReadAllText($cl, [Text.Encoding]::UTF8) }
}

# --- auth ----------------------------------------------------------------
$cred = "protocol=https`nhost=github.com`n" | git credential fill
$tok = ($cred | Where-Object { $_ -like 'password=*' }) -replace 'password=',''
if (-not $tok) { throw "no GitHub credential in Windows Credential Manager (push once first)" }
$repo = 'mizu-kara/233view'
$h = @{ Authorization = "token $tok"; 'User-Agent' = '233view-release' }

function Send-Json([string]$Method, [string]$Url, $Object) {
    # UTF-8 BYTES, not a string -- see the header note about the '??????' bug.
    $json = $Object | ConvertTo-Json -Depth 10
    $bytes = [Text.Encoding]::UTF8.GetBytes($json)
    Invoke-RestMethod -Uri $Url -Method $Method -Headers $h -Body $bytes `
        -ContentType 'application/json; charset=utf-8'
}

# --- find or create the release ------------------------------------------
$rel = $null
try {
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$repo/releases/tags/$Tag" -Headers $h
    Write-Output ("release    : existing " + $Tag)
} catch {
    Write-Output ("release    : creating " + $Tag)
    $rel = Send-Json 'POST' "https://api.github.com/repos/$repo/releases" @{
        tag_name = $Tag
        target_commitish = 'main'
        name = "233VIEW $Tag"
        body = $notes
        draft = $false
        prerelease = (-not $Final)
    }
}

# --- refresh name/body (UTF-8 safe) --------------------------------------
$rel = Send-Json 'PATCH' "https://api.github.com/repos/$repo/releases/$($rel.id)" @{
    name = "233VIEW $Tag"
    body = $notes
    prerelease = (-not $Final)
}
$bad = $rel.body -match '\?\?\?'
Write-Output ("notes      : " + $rel.body.Length + " chars, mojibake=" + $bad)
if ($bad) { Write-Output "WARN: release notes still contain '???' -- check the notes file encoding" }

# --- upload artifacts -----------------------------------------------------
if (-not $SkipUpload) {
    foreach ($a in $rel.assets) {
        Invoke-RestMethod -Uri "https://api.github.com/repos/$repo/releases/assets/$($a.id)" `
            -Method DELETE -Headers $h | Out-Null
    }
    $up = "https://uploads.github.com/repos/$repo/releases/$($rel.id)/assets?name="
    # ONLY artifacts for this version. out/ accumulates older builds, and uploading
    # everything puts a 1.0.0 setup next to the 1.1.0 one (happened on v1.1.0).
    $pattern = "233View-$version-*"
    $files = Get-ChildItem (Join-Path $root 'out') -Filter $pattern |
        Where-Object { $_.Extension -in '.exe', '.zip' }
    if (-not $files) { Write-Output ("WARN: no artifacts matching " + $pattern) }
    foreach ($f in $files) {
        $url = $up + $f.Name
        $r = Invoke-RestMethod -Uri $url -Method POST -Headers $h -InFile $f.FullName `
            -ContentType 'application/octet-stream'
        Write-Output ("asset      : " + $r.name + "  " + [math]::Round($r.size / 1MB, 1) + " MB")
    }
}

Write-Output ("done       : https://github.com/$repo/releases/tag/$Tag")
