param([string]$Directory = $PSScriptRoot)
$ErrorActionPreference = 'Stop'
$hashes = New-Object 'System.Collections.Generic.List[string]'
# Get-FileHash may be unavailable in the Windows PowerShell environment
# inherited by the installer. Use the framework stream API in all hosts.
function Add-PackageLogoDigest([string]$Path) {
    $stream = $null
    try {
        $stream = [IO.File]::OpenRead($Path)
        if ($stream.Length -eq 0 -or $stream.Length -gt 1MB) { return }
        $bytes = $sha.ComputeHash($stream)
        [void]$hashes.Add([BitConverter]::ToString($bytes).Replace('-', ''))
    } catch {
        Write-Verbose "Skipped unreadable icon: $_"
    } finally {
        if ($stream) { $stream.Dispose() }
    }
}
$sha = [Security.Cryptography.SHA256]::Create()
$packages = @()
$packageLookupError = $null
$associationScanError = $null
$associationMatches = 0
$associationAssets = 0
$associationLocations = 0
$associationDirs = 0
try {
    $packages = @(Get-AppxPackage -PackageTypeFilter Main -ErrorAction Stop)
} catch {
    # Get-AppxPackage can be denied in non-elevated host processes while the
    # package files referenced by HKCU associations are still readable.
    $packageLookupError = $_
}
if ($packages.Count -eq 0) {
    # The current user's package repository is readable even when the Appx
    # cmdlet is not. Read manifests directly so application logos stay covered.
    try {
        $repository = 'HKCU:\Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages'
        foreach ($packageKey in @(Get-ChildItem -LiteralPath $repository -ErrorAction Stop)) {
            try {
                $properties = Get-ItemProperty -LiteralPath $packageKey.PSPath -ErrorAction Stop
                $location = [string]$properties.PackageRootFolder
                if (-not $location) { continue }
                $manifestPath = Join-Path $location 'AppxManifest.xml'
                if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) { continue }
                $packages += [pscustomobject]@{
                    PackageFullName = [string]$properties.PackageID
                    InstallLocation = $location
                    ManifestPath = $manifestPath
                }
            } catch { Write-Verbose $_ }
        }
    } catch { Write-Verbose $_ }
}
foreach ($pkg in $packages) {
    if (!$pkg.InstallLocation) { continue }
    try {
        if ($pkg.ManifestPath) {
            $manifest = [xml](Get-Content -LiteralPath $pkg.ManifestPath -Raw -Encoding UTF8 -ErrorAction Stop)
        } else {
            $manifest = Get-AppxPackageManifest -Package $pkg.PackageFullName
        }
        $logos = $manifest.SelectNodes('//@*[contains(local-name(),"Logo")]') |
            ForEach-Object { $_.Value } | Sort-Object -Unique
        foreach ($logo in $logos) {
            if ($logo -notmatch '^[\w ./\\-]+\.png$' -or $logo.Contains('..') -or
                [IO.Path]::IsPathRooted($logo)) { continue }
            $path = Join-Path $pkg.InstallLocation $logo
            $stem = [IO.Path]::GetFileNameWithoutExtension($path)
            Get-ChildItem -LiteralPath ([IO.Path]::GetDirectoryName($path)) -File -Filter "$stem*.png" -ErrorAction SilentlyContinue |
                Where-Object { ($_.BaseName -eq $stem -or $_.BaseName.StartsWith("$stem.")) -and $_.Length -le 1MB } |
                ForEach-Object { Add-PackageLogoDigest $_.FullName }
        }
    } catch { Write-Verbose $_ }
}
# File-association icons are not necessarily manifest Logo attributes. Record
# PNG resources referenced by AppX DefaultIcon as well. The thumbnail handler
# matches the complete PNG bytes against these digests; anonymous Shell streams
# have no path to check.
try {
    $packagesByName = @{}
    foreach ($pkg in $packages) {
        if ($pkg.InstallLocation) { $packagesByName[$pkg.PackageFullName] = $pkg.InstallLocation }
    }
    $classNames = @(Get-ChildItem -LiteralPath 'Registry::HKEY_CLASSES_ROOT' -Name -ErrorAction Stop |
        Where-Object { $_ -like 'AppX*' })
    foreach ($className in $classNames) {
        $classKey = "Registry::HKEY_CLASSES_ROOT\$className"
        $remoteIcon = [string](Get-ItemProperty -LiteralPath "$classKey\DefaultIcon" -ErrorAction SilentlyContinue).'(default)'
        if ($remoteIcon -notmatch '^@\{(?<package>[^?}]+)\?ms-resource://[^/]+(?<resource>/Files/[^}]+\.png)\}.*$') { continue }
        $associationMatches++
        $packageIdentity = $Matches.package
        $relative = $Matches.resource.TrimStart('/').Replace('/', '\')
        $installLocation = $packagesByName[$packageIdentity]
        if (-not $installLocation) {
            $identity = @($packagesByName.Keys | Where-Object {
                $_ -eq $packageIdentity -or $_.StartsWith($packageIdentity + '_', [StringComparison]::OrdinalIgnoreCase)
            })
            if ($identity.Count -eq 1) { $installLocation = $packagesByName[$identity[0]] }
        }
        if (-not $installLocation) {
            # Fall back to the actually installed AppX executable. The
            # DefaultIcon ms-resource path "Files/Assets/x.png" is an MRT
            # resource name, not always a literal path below the package root.
            $command = [string](Get-ItemProperty -LiteralPath "$classKey\shell\open\command" -ErrorAction SilentlyContinue).'(default)'
            if ($command -match '^\s*"([^"]+\.exe)"') { $executable = $Matches[1] }
            elseif ($command -match '^\s*([^\s]+\.exe)') { $executable = $Matches[1] }
            else { $executable = $null }
            if ($executable) {
                $rootIndex = $executable.IndexOf('\WindowsApps\', [StringComparison]::OrdinalIgnoreCase)
                if ($rootIndex -ge 0) {
                    $segments = $executable.Substring($rootIndex + 1).Split('\')
                    if ($segments.Count -ge 3 -and
                        ($segments[1] -eq $packageIdentity -or
                         $segments[1].StartsWith($packageIdentity + '_', [StringComparison]::OrdinalIgnoreCase))) {
                        $installLocation = $executable.Substring(0, $rootIndex + 1) + $segments[0] + '\' + $segments[1]
                    }
                }
            }
        }
        if (-not $installLocation) { continue }
        $associationLocations++
        $assets = New-Object 'System.Collections.Generic.List[string]'
        $logicalRoot = $relative -replace '^(?i:Files)\\', ''
        foreach ($tryRelative in @($relative, $logicalRoot)) {
            $candidate = Join-Path $installLocation $tryRelative
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { [void]$assets.Add($candidate) }
        }
        if ($assets.Count -eq 0) {
            $stem = [IO.Path]::GetFileNameWithoutExtension($logicalRoot)
            $assetDir = Join-Path $installLocation (Split-Path -Parent $logicalRoot)
            if (Test-Path -LiteralPath $assetDir -PathType Container) {
                $associationDirs++
                Get-ChildItem -LiteralPath $assetDir -File -Recurse -Filter "$stem*.png" -ErrorAction SilentlyContinue |
                    Where-Object { ($_.BaseName -eq $stem -or $_.BaseName.StartsWith("$stem.")) -and $_.Length -le 1MB } |
                    ForEach-Object { [void]$assets.Add($_.FullName) }
            }
        }
        foreach ($asset in $assets) {
            $associationAssets++
            Add-PackageLogoDigest $asset
        }
    }
} catch { $associationScanError = "$_" }
$sha.Dispose()
if ($hashes.Count -eq 0) {
    $detail = if ($packageLookupError) { " AppX enumeration failed: $packageLookupError" } else { '' }
    $detail += " Association scan: matches=$associationMatches locations=$associationLocations dirs=$associationDirs assets=$associationAssets error=$associationScanError"
    throw "No package logos found.$detail"
}
$target = Join-Path $Directory 'package-logos.sha256'
# An installer, viewer and scheduled task can overlap. Never expose a
# partial file, overwrite another writer's temporary file or drop a good
# index on a transient sharing violation.
$temp = "$target.$([Guid]::NewGuid().ToString('N')).tmp"
try {
    $unique = [string[]]@($hashes | Sort-Object -Unique)
    [IO.File]::WriteAllLines($temp, $unique, [Text.Encoding]::ASCII)
    for ($attempt = 1; ; $attempt++) {
        try {
            if ([IO.File]::Exists($target)) { [IO.File]::Replace($temp, $target, [NullString]::Value) }
            else { [IO.File]::Move($temp, $target) }
            break
        } catch {
            if ($attempt -ge 5) { throw }
            Start-Sleep -Milliseconds (100 * $attempt)
        }
    }
    Write-Output "Package logo index: $($unique.Count) digests"
} finally {
    if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) }
}
