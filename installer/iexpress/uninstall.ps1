param(
    [string]$Target = '',
    [switch]$Silent,
    [switch]$KeepUserData
)
$ErrorActionPreference = 'Stop'
function Say([string]$Message) { Write-Host ("[233VIEW] " + $Message) }

$baseDir = if ($Target) { $Target } else { $PSScriptRoot }
$targetFull = [IO.Path]::GetFullPath($baseDir).TrimEnd('\')
$localRoot = [IO.Path]::GetFullPath($env:LOCALAPPDATA).TrimEnd('\')
if (-not $targetFull.StartsWith($localRoot + '\', [StringComparison]::OrdinalIgnoreCase) -or $targetFull -eq $localRoot) {
    throw "Uninstall directory is outside the current user's LocalAppData: $targetFull"
}
$exePath = Join-Path $targetFull '233View.exe'
$registerScript = Join-Path $targetFull 'register-thumb.ps1'
$thumbDll = Join-Path $targetFull '233View.Thumb.dll'
if (-not (Test-Path -LiteralPath $exePath -PathType Leaf) -or
    -not (Test-Path -LiteralPath $registerScript -PathType Leaf) -or
    -not (Test-Path -LiteralPath $thumbDll -PathType Leaf)) {
    throw "This does not look like a complete 233View installation: $targetFull"
}

$deleteData = $false
if (-not $Silent -and -not $KeepUserData) {
    Add-Type -AssemblyName System.Windows.Forms
    $answer = [System.Windows.Forms.MessageBox]::Show(
        "Also delete 233View settings and cache?`r`nChoose No to keep them.",
        "Uninstall 233VIEW",
        [System.Windows.Forms.MessageBoxButtons]::YesNoCancel,
        [System.Windows.Forms.MessageBoxIcon]::Question)
    if ($answer -eq [System.Windows.Forms.DialogResult]::Cancel) { exit 2 }
    $deleteData = ($answer -eq [System.Windows.Forms.DialogResult]::Yes)
}

Say 'Closing 233View...'
foreach ($name in @('233View', '233Render')) {
    Get-Process -Name $name -ErrorAction SilentlyContinue | ForEach-Object {
        Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
    }
}
Say 'Unregistering Explorer thumbnail provider...'
foreach ($process in @(Get-Process -Name dllhost -ErrorAction SilentlyContinue)) {
    try {
        $ours = @($process.Modules | Where-Object { $_.ModuleName -like '*View.Thumb*' })
        if ($ours.Count -gt 0) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
    } catch { }
}

$restoreFile = Join-Path $env:LOCALAPPDATA '233View\showtype-restore.txt'
if (Test-Path -LiteralPath $restoreFile -PathType Leaf) {
    $lines = @(Get-Content -LiteralPath $restoreFile)
    if ($lines -contains 'Managed=1') {
        $regKey = 'HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
        if ($lines -contains 'HadValue=0') {
            & reg.exe delete $regKey /v ShowTypeOverlay /f *> $null
            if ($LASTEXITCODE -eq 0) { Remove-Item -LiteralPath $restoreFile -Force }
        } else {
            $original = @($lines | Where-Object { $_ -match '^Original=' } | Select-Object -First 1)
            if ($original.Count -gt 0) {
                $value = ($original[0] -replace '^Original=', '')
                & reg.exe add $regKey /v ShowTypeOverlay /t REG_DWORD /d $value /f *> $null
                if ($LASTEXITCODE -eq 0) { Remove-Item -LiteralPath $restoreFile -Force }
            }
        }
    }
}

# Upgraded Inno installations store their overlay snapshot in HKCU instead of
# the portable file. Restore a managed new-format snapshot exactly; for the
# legacy snapshot only turn the overlay back on when it was originally on and
# is currently off, so a later manual user choice is not overwritten.
$advanced = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
$overlayDone = $false
try {
    $backup = Get-ItemProperty -LiteralPath 'HKCU:\Software\233View\OverlayBackup' -ErrorAction Stop
    if ($null -ne $backup.Managed -and [int]$backup.Managed -ne 0) {
        $names = @($backup.PSObject.Properties.Name)
        if ($null -ne $backup.HadValue -and [int]$backup.HadValue -ne 0 -and $names -contains 'Original') {
            Set-ItemProperty -LiteralPath $advanced -Name 'ShowTypeOverlay' -Value ([int]$backup.Original) -ErrorAction Stop
        } else {
            Remove-ItemProperty -LiteralPath $advanced -Name 'ShowTypeOverlay' -ErrorAction SilentlyContinue
        }
        $overlayDone = $true
    }
} catch { }
if (-not $overlayDone) {
    try {
        $legacy = Get-ItemProperty -LiteralPath 'HKCU:\Software\233View\UninstallData' -ErrorAction Stop
        $names = @($legacy.PSObject.Properties.Name)
        if ($names -contains 'HadShowTypeOverlay' -and [int]$legacy.HadShowTypeOverlay -ne 0 -and
            $names -contains 'ShowTypeOverlayOld' -and [int]$legacy.ShowTypeOverlayOld -ne 0) {
            $current = Get-ItemProperty -LiteralPath $advanced -Name 'ShowTypeOverlay' -ErrorAction SilentlyContinue
            if ($null -ne $current -and [int]$current.ShowTypeOverlay -eq 0) {
                Set-ItemProperty -LiteralPath $advanced -Name 'ShowTypeOverlay' -Value ([int]$legacy.ShowTypeOverlayOld) -ErrorAction Stop
            }
        }
    } catch { }
}

& powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $registerScript -Dll $thumbDll -Unregister
if ($LASTEXITCODE -ne 0) { throw "Thumbnail unregistration failed ($LASTEXITCODE); installation files were kept." }

$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{A1B2C3D4-E5F6-4789-9ABC-DEF012345678}_is1'
$registryKeys = @(
    $uninstallKey,
    'HKCU:\Software\233View\CacheMigration',
    'HKCU:\Software\233View\InstallData',
    'HKCU:\Software\233View\UninstallData',
    'HKCU:\Software\233View\OverlayBackup',
    'HKCU:\Software\Classes\233VIEW.Image',
    'HKCU:\Software\Classes\Applications\233View.exe',
    'HKCU:\Software\233VIEW\Capabilities'
)
foreach ($key in $registryKeys) {
    if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
}
Remove-ItemProperty -LiteralPath 'HKCU:\Software\RegisteredApplications' -Name '233VIEW' -ErrorAction SilentlyContinue
try {
    $brandKey = Get-Item -LiteralPath 'HKCU:\Software\233View' -ErrorAction Stop
    if (@($brandKey.GetSubKeyNames()).Count -eq 0 -and @($brandKey.GetValueNames()).Count -eq 0) {
        Remove-Item -LiteralPath 'HKCU:\Software\233View' -Force
    }
} catch { }

$programs = [Environment]::GetFolderPath([Environment+SpecialFolder]::Programs)
$menuDir = Join-Path $programs '233View'
foreach ($name in @('233View.lnk', 'Uninstall 233View.lnk', 'Uninstall 233VIEW.lnk')) {
    Remove-Item -LiteralPath (Join-Path $menuDir $name) -Force -ErrorAction SilentlyContinue
}
if (Test-Path -LiteralPath $menuDir) {
    try {
        if (@(Get-ChildItem -LiteralPath $menuDir -Force -ErrorAction Stop).Count -eq 0) {
            Remove-Item -LiteralPath $menuDir -Force
        }
    } catch { }
}
$desktopLink = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)) '233View.lnk'
Remove-Item -LiteralPath $desktopLink -Force -ErrorAction SilentlyContinue

if ($deleteData) {
    Say 'Removing settings and cache...'
    foreach ($dir in @(
        (Join-Path $env:LOCALAPPDATA '233View'),
        (Join-Path $env:LOCALAPPDATA 'cache\233View'),
        (Join-Path $env:APPDATA '233View'))) {
        if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
    }
}

Say 'Uninstall completed.'
exit 0
