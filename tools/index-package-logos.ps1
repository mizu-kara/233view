param([string]$Directory = $PSScriptRoot)
$ErrorActionPreference = 'Stop'
$hashes = foreach ($pkg in Get-AppxPackage -PackageTypeFilter Main) {
    if (!$pkg.InstallLocation) { continue }
    try {
        $manifest = Get-AppxPackageManifest -Package $pkg.PackageFullName
        $logos = $manifest.SelectNodes('//@*[contains(local-name(),"Logo")]') |
            ForEach-Object { $_.Value } | Sort-Object -Unique
        foreach ($logo in $logos) {
            if ($logo -notmatch '^[\w ./\\-]+\.png$' -or $logo.Contains('..') -or
                [IO.Path]::IsPathRooted($logo)) { continue }
            $path = Join-Path $pkg.InstallLocation $logo
            $stem = [IO.Path]::GetFileNameWithoutExtension($path)
            Get-ChildItem -LiteralPath ([IO.Path]::GetDirectoryName($path)) -File -Filter "$stem*.png" -ErrorAction SilentlyContinue |
                Where-Object { ($_.BaseName -eq $stem -or $_.BaseName.StartsWith("$stem.")) -and $_.Length -le 1MB } |
                Get-FileHash -Algorithm SHA256 -ErrorAction SilentlyContinue |
                ForEach-Object { $_.Hash }
        }
    } catch { Write-Verbose $_ }
}
if (!$hashes) { throw 'No package logos found' }
$target = Join-Path $Directory 'package-logos.sha256'
$hashes | Sort-Object -Unique | Set-Content -LiteralPath "$target.tmp" -Encoding ascii
Move-Item -LiteralPath "$target.tmp" -Destination $target -Force
