# make-file-icons.ps1 -- render the format SVGs into multi-size .ico files.
#
# The 19 format icons ship as SVG (resources/icons/files/*.svg) and are used by the
# viewer at runtime. Explorer's "type" icon needs real .ico files, registered per
# extension as DefaultIcon (docs/04 S8 / docs/06 S6.4).
#
# Pipeline: 233Render.exe --out - (stdout, --exact) -> PNG per size -> Pillow -> .ico
# 233Render's --out <file> path is broken (img.save to a file fails while the stdout
# path succeeds), so bytes are captured through cmd redirection instead.
#
# Needs: dist\233Render.exe (run build.ps1 first) + Python with Pillow.
# Keep this file ASCII-only (PowerShell 5.1 parses BOM-less UTF-8 as ANSI).
param(
    [string]$OutDir = '',
    [string]$Python = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$render = Join-Path $root 'dist\233Render.exe'
$svgDir = Join-Path $root 'resources\icons\files'
$icoDir = if ($OutDir) { $OutDir } else { Join-Path $root 'resources\icons\files' }

if (-not (Test-Path $render)) { throw "233Render.exe not found - run tools\build.ps1 first" }
if (-not (Test-Path $svgDir)) { throw "SVG source dir not found: $svgDir" }

if (-not $Python) {
    $cand = @(
        'C:\Users\XD\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe',
        (Get-Command python -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
    ) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
    $Python = $cand
}
if (-not $Python) { throw "python not found; pass -Python <path>" }

New-Item -ItemType Directory -Force -Path $icoDir | Out-Null
$sizes = @(16, 32, 48, 64, 128, 256)
$tmp = Join-Path $env:TEMP ("v233-ico-" + [guid]::NewGuid().ToString('N').Substring(0, 6))
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

$built = 0
try {
    $svgs = Get-ChildItem $svgDir -Filter '*.svg'
    foreach ($svg in $svgs) {
        $base = [IO.Path]::GetFileNameWithoutExtension($svg.Name)
        $pngs = @()
        foreach ($s in $sizes) {
            $png = Join-Path $tmp ("{0}_{1}.png" -f $base, $s)
            # cmd redirection keeps the byte stream intact (PowerShell '>' would not)
            cmd /c "`"$render`" --in `"$($svg.FullName)`" --out - --size $s --exact > `"$png`"" 2>$null
            if (-not (Test-Path $png) -or (Get-Item $png).Length -lt 100) {
                Write-Output ("WARN render failed: {0} @ {1}" -f $base, $s)
                continue
            }
            # a 0-byte or text-mangled capture would still exist; verify PNG magic
            $head = [IO.File]::ReadAllBytes($png)
            if ($head.Length -lt 8 -or $head[0] -ne 0x89 -or $head[1] -ne 0x50) {
                Write-Output ("WARN not a PNG: {0} @ {1}" -f $base, $s)
                Remove-Item $png -Force -ErrorAction SilentlyContinue
                continue
            }
            $pngs += $png
        }
        if ($pngs.Count -eq 0) { continue }

        $ico = Join-Path $icoDir ("$base.ico")
        $pyScript = @"
import sys
from PIL import Image
pngs = sys.argv[1:-1]
out = sys.argv[-1]
imgs = [Image.open(p).convert('RGBA') for p in pngs]
imgs.sort(key=lambda i: i.size[0])
biggest = imgs[-1]
biggest.save(out, format='ICO', append_images=imgs[:-1],
             sizes=[(i.size[0], i.size[1]) for i in imgs])
print('%d sizes' % len(imgs))
"@
        $pyFile = Join-Path $tmp 'pack.py'
        [IO.File]::WriteAllText($pyFile, $pyScript, [Text.UTF8Encoding]::new($false))
        & $Python $pyFile @pngs $ico
        if (Test-Path $ico) {
            $built++
            Write-Output ("ico        : {0}  {1} KB" -f (Split-Path -Leaf $ico), [math]::Round((Get-Item $ico).Length / 1KB))
        }
    }
} finally {
    Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output ("done       : $built .ico files -> $icoDir")
