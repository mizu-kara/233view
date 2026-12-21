# register-thumb.ps1 -- register / unregister the 233View thumbnail handler
# usage:
#   .\register-thumb.ps1 -Dll <path to 233View.Thumb.dll>              # HKCU, no admin
#   .\register-thumb.ps1 -Dll ... -Scope Machine                      # HKLM, needs admin
#   .\register-thumb.ps1 -Dll ... -Unregister                         # unregister
param(
    [Parameter(Mandatory = $true)][string]$Dll,
    [ValidateSet('User', 'Machine')][string]$Scope = 'User',
    [switch]$Unregister,
    [switch]$ClearThumbnailCache
)

$ErrorActionPreference = 'Stop'

# {7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}
$CLSID = '{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}'
$THUMB_HANDLER = '{e357fccd-a995-4576-b01f-234630154e96}'
# NOTE: .ico is deliberately NOT registered. Icon files carry the shell's own
# icons for apps and folders; taking them over would stamp a format badge onto
# other programs' icons. Windows renders .ico thumbnails natively.
$EXTENSIONS = @('.psd', '.psb', '.ai', '.pdf', '.eps', '.svg',
                '.png', '.jpg', '.jpeg', '.gif', '.bmp', '.tif', '.tiff',
                '.heic', '.heif', '.avif', '.jxr', '.wdp')
$NAME = '233View Thumbnail Provider'

Add-Type -Namespace V233 -Name Shell -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("shell32.dll")]
public static extern void SHChangeNotify(int eventId, uint flags, System.IntPtr item1, System.IntPtr item2);
'@

function Get-Root {
    if ($Scope -eq 'Machine') { 'Registry::HKEY_LOCAL_MACHINE\SOFTWARE\Classes' }
    else { 'Registry::HKEY_CURRENT_USER\Software\Classes' }
}

$root = Get-Root
$dllPath = (Resolve-Path -LiteralPath $Dll).Path

# Only remove a ShellEx handler when its default value is our CLSID.
# {e357fccd-a995-4576-b01f-234630154e96} is the shared IThumbnailProvider GUID:
# every product's handler lives under it, so an unconditional delete would wipe
# another product's registration.
function Remove-HandlerIfOurs {
    param([string]$Key)
    if (-not (Test-Path -LiteralPath $Key)) { return }
    $cur = (Get-ItemProperty -LiteralPath $Key -ErrorAction SilentlyContinue).'(default)'
    if ([string]::Equals([string]$cur, $CLSID, [System.StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $Key -Recurse -Force
        "removed $Key"
    } else {
        "kept $Key (belongs to another handler)"
    }
}

function Remove-DefaultIconIfOurs {
    param([string]$Extension)
    $key = "$root\$Extension\DefaultIcon"
    if (-not (Test-Path -LiteralPath $key)) { return }
    $current = [string](Get-ItemProperty -LiteralPath $key -ErrorAction SilentlyContinue).'(default)'
    if (-not $current) { return }
    $value = $current.Trim()
    if ($value -match '^\s*"([^"]+)"(?:\s*,\s*-?\d+)?\s*$') {
        $value = $Matches[1]
    } elseif ($value -match '^(.*?)\s*,\s*-?\d+\s*$') {
        $value = $Matches[1]
    }
    $expected = Join-Path $iconsDir (($Extension -replace '^\.', '') + '.ico')
    try {
        $actualFull = [IO.Path]::GetFullPath($value)
        $expectedFull = [IO.Path]::GetFullPath($expected)
    } catch { return }
    if ([string]::Equals($actualFull, $expectedFull, [System.StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $key -Recurse -Force
        "removed $key"
    } else {
        "kept $key (belongs to another icon)"
    }
}

function Set-IndexRefreshTask {
    param([bool]$Remove)
    $script = Join-Path $PSScriptRoot 'register-icon-index-task.ps1'
    if (-not (Test-Path -LiteralPath $script -PathType Leaf)) {
        if ($Remove) { return }
        Write-Warning "Index refresh task helper missing: $script"
        return
    }
    try {
        if ($Remove) {
            & powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $script `
                -Directory (Split-Path -Parent $dllPath) -Unregister
        } else {
            & powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $script `
                -Directory (Split-Path -Parent $dllPath)
        }
        if ($LASTEXITCODE -ne 0) { throw "helper exited with code $LASTEXITCODE" }
    } catch {
        if ($Remove) { throw }
        Write-Warning "Package logo index task unavailable: $_"
    }
}

# File-type icons (DefaultIcon) for OUR formats only -- never overwrite system
# formats such as .png/.jpg, which already have thumbnails and icons.
$OWN_FORMATS = @('.psd', '.psb', '.ai', '.pdf', '.eps', '.svg', 
                    '.fbx', '.glb', '.gltf', '.obj', '.stl')
$iconsDir = Join-Path (Split-Path -Parent $dllPath) 'icons'

if ($Unregister) {
    Set-IndexRefreshTask $true
    foreach ($ext in $OWN_FORMATS) {
        Remove-DefaultIconIfOurs $ext
    }
    foreach ($ext in $EXTENSIONS) {
        $p = "$root\$ext\ShellEx\$THUMB_HANDLER"
        Remove-HandlerIfOurs $p
    }
    # Cleared even though it is no longer in $EXTENSIONS: earlier builds took
    # .ico over, and Windows keeps the stale registration until it is removed.
    $p = "$root\.ico\ShellEx\$THUMB_HANDLER"
    Remove-HandlerIfOurs $p
    # Also drop any ProgID that points at our CLSID without us registering it
    # (AsepriteFile was found doing exactly that on a real machine).
    $p = "$root\AsepriteFile\ShellEx\$THUMB_HANDLER"
    Remove-HandlerIfOurs $p
    $p = "$root\CLSID\$CLSID"
    if (Test-Path $p) { Remove-Item -LiteralPath $p -Recurse -Force; "removed $p" }
    Remove-Item -LiteralPath (Join-Path (Split-Path $dllPath) 'package-logos.sha256') -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath 'HKCU:\Software\233View\CacheMigration' -Recurse -Force -ErrorAction SilentlyContinue
} else {
    New-Item -Path "$root\CLSID\$CLSID" -Force | Out-Null
    Set-ItemProperty -LiteralPath "$root\CLSID\$CLSID" -Name '(default)' -Value $NAME
    New-Item -Path "$root\CLSID\$CLSID\InprocServer32" -Force | Out-Null
    Set-ItemProperty -LiteralPath "$root\CLSID\$CLSID\InprocServer32" -Name '(default)' -Value $dllPath
    Set-ItemProperty -LiteralPath "$root\CLSID\$CLSID\InprocServer32" -Name 'ThreadingModel' -Value 'Apartment'

    foreach ($ext in $EXTENSIONS) {
        $p = "$root\$ext\ShellEx\$THUMB_HANDLER"
        New-Item -Path $p -Force | Out-Null
        Set-ItemProperty -LiteralPath $p -Name '(default)' -Value $CLSID
        "registered $ext -> $CLSID"
    }
    # Sweep registrations this build no longer creates. Without this, upgrading
    # from a build that took .ico over leaves the badge on every program icon.
    foreach ($stale in @("$root\.ico\ShellEx\$THUMB_HANDLER",
                         "$root\AsepriteFile\ShellEx\$THUMB_HANDLER")) {
        Remove-HandlerIfOurs $stale
    }
    "registered CLSID -> $dllPath  (scope=$Scope)"
    try { & (Join-Path $PSScriptRoot 'index-package-logos.ps1') -Directory (Split-Path $dllPath) }
    catch {
        Write-Warning "Package logo index unavailable: $_"
        if (-not (Test-Path -LiteralPath (Join-Path (Split-Path $dllPath) 'package-logos.sha256'))) {
            foreach ($ext in $EXTENSIONS) {
                $p = "$root\$ext\ShellEx\$THUMB_HANDLER"
                Remove-HandlerIfOurs $p
            }
            $p = "$root\CLSID\$CLSID"
            if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
            throw 'Package logo index unavailable and no existing index can be reused; registration rolled back.'
        }
    }

    foreach ($ext in $OWN_FORMATS) {
        $ico = Join-Path $iconsDir (($ext -replace '^\.', '') + '.ico')
        if (-not (Test-Path $ico)) { continue }
        $p = "$root\$ext\DefaultIcon"
        New-Item -Path $p -Force | Out-Null
        Set-ItemProperty -LiteralPath $p -Name '(default)' -Value $ico
        "file icon  $ext -> $ico"
    }
    Set-IndexRefreshTask $false
}

# Cache invalidation is opt-in; a first registration must leave Explorer's
# existing cache untouched. Inno/portable upgrade logic opts in for migrations.
if ($ClearThumbnailCache) {
    $cachePath = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Explorer'
    $failedCache = @()
    Get-ChildItem -LiteralPath $cachePath -Filter 'thumbcache_*.db' -ErrorAction SilentlyContinue |
        ForEach-Object {
            try { Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Stop; "cleared $($_.Name)" }
            catch { $failedCache += $_.FullName; Write-Warning "Could not remove $($_.Name): $_" }
        }
    if ($failedCache.Count -gt 0) {
        throw "Thumbnail cache migration incomplete; $($failedCache.Count) file(s) remain."
    }
}

[V233.Shell]::SHChangeNotify(0x08000000, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero)  # SHCNE_ASSOCCHANGED
"notified shell"
