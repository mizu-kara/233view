param()
$ErrorActionPreference = 'Stop'
$cachePath = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Explorer'
$markerPath = 'Software\233View\CacheMigration'
$markerName = 'ThumbnailCacheMigration'
$markerValue = 'package-icon-badge-v1'
$localMarker = Join-Path $env:LOCALAPPDATA '233View\cache-migration-package-icon-badge-v1.done'

$old = $null
try { $old = (Get-ItemProperty -LiteralPath "HKCU:\$markerPath" -Name $markerName -ErrorAction Stop).$markerName }
catch { }
$localDone = Test-Path -LiteralPath $localMarker -PathType Leaf
if ($old -eq $markerValue -or $localDone) {
    New-Item -ItemType Directory -Path (Split-Path -Parent $localMarker) -Force | Out-Null
    Set-Content -LiteralPath $localMarker -Value $markerValue -Encoding ASCII
    exit 0
}

$failed = @()
try {
    $cacheFiles = @()
    if (Test-Path -LiteralPath $cachePath -PathType Container) {
        $cacheFiles = @(Get-ChildItem -LiteralPath $cachePath -Filter 'thumbcache_*.db' -ErrorAction Stop)
    }
    foreach ($file in $cacheFiles) {
        try { Remove-Item -LiteralPath $file.FullName -Force -ErrorAction Stop }
        catch { $failed += $file.FullName; Write-Warning "Could not remove $($file.FullName): $_" }
    }
} catch {
    throw "Could not enumerate thumbnail cache; migration marker was not written: $_"
}
if ($failed.Count -gt 0) {
    Remove-Item -LiteralPath $localMarker -Force -ErrorAction SilentlyContinue
    throw "Thumbnail cache migration incomplete; marker was not written ($($failed.Count) file(s) remain)"
}

New-Item -ItemType Directory -Path (Split-Path -Parent $localMarker) -Force | Out-Null
Set-Content -LiteralPath $localMarker -Value $markerValue -Encoding ASCII
try {
    New-Item -Path "HKCU:\$markerPath" -Force | Out-Null
    New-ItemProperty -LiteralPath "HKCU:\$markerPath" -Name $markerName -Value $markerValue `
        -PropertyType String -Force | Out-Null
}
catch {
    Write-Warning "Local migration marker was written; HKCU mirror could not be updated: $_"
}
