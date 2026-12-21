param()
$ErrorActionPreference = 'Stop'
$cachePath = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Explorer'
$markerPath = 'Software\233View\CacheMigration'
$markerName = 'ThumbnailCacheMigration'
$markerValue = 'package-icon-badge-v2'
$localMarker = Join-Path $env:LOCALAPPDATA '233View\cache-migration-package-icon-badge-v2.done'

$old = $null
try { $old = (Get-ItemProperty -LiteralPath "HKCU:\$markerPath" -Name $markerName -ErrorAction Stop).$markerName }
catch { }
$localDone = Test-Path -LiteralPath $localMarker -PathType Leaf
if ($old -eq $markerValue -or $localDone) {
    New-Item -ItemType Directory -Path (Split-Path -Parent $localMarker) -Force | Out-Null
    Set-Content -LiteralPath $localMarker -Value $markerValue -Encoding ASCII
    exit 0
}

function Stop-ThumbHosts {
    Get-Process -Name dllhost -ErrorAction SilentlyContinue | ForEach-Object {
        try {
            if ($_.Modules | Where-Object { $_.ModuleName -like '*View.Thumb*' }) {
                Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
            }
        } catch { }
    }
}

function Stop-ExplorerProcesses {
    Get-Process -Name explorer -ErrorAction SilentlyContinue |
        ForEach-Object { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
    Start-Sleep -Milliseconds 180
}

function Start-Explorer {
    Start-Process -FilePath (Join-Path $env:SystemRoot 'explorer.exe') -ErrorAction Stop | Out-Null
    for ($i = 0; $i -lt 32; $i++) {
        Start-Sleep -Milliseconds 250
        if (Get-Process -Name explorer -ErrorAction SilentlyContinue) { return }
    }
    throw 'Explorer did not restart after cache migration'
}

$explorerWasRunning = @(Get-Process -Name explorer -ErrorAction SilentlyContinue).Count -gt 0
$stoppedExplorer = $false
$restartedExplorer = $false
try {
    Stop-ThumbHosts
    if ($explorerWasRunning) {
        Stop-ExplorerProcesses
        $stoppedExplorer = $true
    }

    $cacheFiles = @()
    if (Test-Path -LiteralPath $cachePath -PathType Container) {
        foreach ($pattern in @('thumbcache_*.db', 'iconcache_*.db')) {
            $cacheFiles += @(Get-ChildItem -LiteralPath $cachePath -Filter $pattern -Force -ErrorAction Stop)
        }
    }

    $failed = @()
    foreach ($file in $cacheFiles) {
        $removed = $false
        for ($attempt = 0; $attempt -lt 24; $attempt++) {
            try {
                Remove-Item -LiteralPath $file.FullName -Force -ErrorAction Stop
                $removed = $true
                break
            } catch {
                # Windows can auto-restart Explorer while caches are being
                # removed. Put the new shell process down again and retry.
                if ($explorerWasRunning) { Stop-ExplorerProcesses }
                Stop-ThumbHosts
                Start-Sleep -Milliseconds 140
            }
        }
        if (-not $removed) { $failed += $file.FullName }
    }
    if ($failed.Count -gt 0) {
        throw ("Cache migration incomplete; {0} file(s) remain: {1}" -f $failed.Count, ($failed -join '; '))
    }

    if ($explorerWasRunning) {
        Start-Sleep -Milliseconds 350
        if (-not (Get-Process -Name explorer -ErrorAction SilentlyContinue)) {
            Start-Explorer
            $restartedExplorer = $true
        } else {
            $restartedExplorer = $true
        }
        Start-Sleep -Milliseconds 600
        $ie4uinit = Join-Path $env:SystemRoot 'System32\ie4uinit.exe'
        if (Test-Path -LiteralPath $ie4uinit -PathType Leaf) {
            try { & $ie4uinit -show | Out-Null } catch { Write-Warning ("ie4uinit -show failed: " + $_) }
        }
    }

    New-Item -ItemType Directory -Path (Split-Path -Parent $localMarker) -Force | Out-Null
    Set-Content -LiteralPath $localMarker -Value $markerValue -Encoding ASCII
    try {
        New-Item -Path "HKCU:\$markerPath" -Force | Out-Null
        New-ItemProperty -LiteralPath "HKCU:\$markerPath" -Name $markerName -Value $markerValue `
            -PropertyType String -Force | Out-Null
    } catch {
        Write-Warning "Local migration marker was written; HKCU mirror could not be updated: $_"
    }
    "cleared thumbcache/iconcache; restartExplorer=$restartedExplorer"
} catch {
    if ($explorerWasRunning -and -not $restartedExplorer) {
        try {
            if (-not (Get-Process -Name explorer -ErrorAction SilentlyContinue)) { Start-Explorer }
        } catch { Write-Warning ("Explorer restart failed: " + $_) }
    }
    Remove-Item -LiteralPath $localMarker -Force -ErrorAction SilentlyContinue
    throw
}
