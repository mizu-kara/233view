# register-thumb.ps1 -- register / unregister the 233View thumbnail handler
# usage:
#   .\register-thumb.ps1 -Dll <path to 233View.Thumb.dll>              # HKCU, no admin
#   .\register-thumb.ps1 -Dll ... -Scope Machine                      # HKLM, needs admin
#   .\register-thumb.ps1 -Dll ... -Unregister                         # unregister
param(
    [Parameter(Mandatory = $true)][string]$Dll,
    [ValidateSet('User', 'Machine')][string]$Scope = 'User',
    [switch]$Unregister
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

# File-type icons (DefaultIcon) for OUR formats only -- never overwrite system
# formats such as .png/.jpg, which already have thumbnails and icons.
$OWN_FORMATS = @('.psd', '.psb', '.ai', '.pdf', '.eps', '.svg', 
                    '.fbx', '.glb', '.gltf', '.obj', '.stl')
$iconsDir = Join-Path (Split-Path -Parent $dllPath) 'icons'

if ($Unregister) {
    foreach ($ext in $OWN_FORMATS) {
        $p = "$root\$ext\DefaultIcon"
        if (Test-Path $p) { Remove-Item -LiteralPath $p -Recurse -Force; "removed $p" }
    }
    foreach ($ext in $EXTENSIONS) {
        $p = "$root\$ext\ShellEx\$THUMB_HANDLER"
        if (Test-Path $p) { Remove-Item -LiteralPath $p -Recurse -Force; "removed $p" }
    }
    # Cleared even though it is no longer in $EXTENSIONS: earlier builds took
    # .ico over, and Windows keeps the stale registration until it is removed.
    $p = "$root\.ico\ShellEx\$THUMB_HANDLER"
    if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force; "removed $p" }
    # Also drop any ProgID that points at our CLSID without us registering it
    # (AsepriteFile was found doing exactly that on a real machine).
    $p = "$root\AsepriteFile\ShellEx\$THUMB_HANDLER"
    if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force; "removed $p" }
    $p = "$root\CLSID\$CLSID"
    if (Test-Path $p) { Remove-Item -LiteralPath $p -Recurse -Force; "removed $p" }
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
        if (Test-Path -LiteralPath $stale) {
            Remove-Item -LiteralPath $stale -Recurse -Force
            "removed stale $stale"
        }
    }
    "registered CLSID -> $dllPath  (scope=$Scope)"

    foreach ($ext in $OWN_FORMATS) {
        $ico = Join-Path $iconsDir (($ext -replace '^\.', '') + '.ico')
        if (-not (Test-Path $ico)) { continue }
        $p = "$root\$ext\DefaultIcon"
        New-Item -Path $p -Force | Out-Null
        Set-ItemProperty -LiteralPath $p -Name '(default)' -Value $ico
        "file icon  $ext -> $ico"
    }
}

# clear the thumbnail cache and notify the shell
Get-ChildItem "$env:LOCALAPPDATA\Microsoft\Windows\Explorer" -Filter 'thumbcache_*.db' -ErrorAction SilentlyContinue |
    ForEach-Object { try { Remove-Item $_.FullName -Force -ErrorAction Stop; "cleared $($_.Name)" } catch { "skip $($_.Name): $($_.Exception.Message)" } }

[V233.Shell]::SHChangeNotify(0x08000000, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero)  # SHCNE_ASSOCCHANGED
"notified shell"
