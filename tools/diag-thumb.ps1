# diag-thumb.ps1 -- report which image files fail to produce a thumbnail
#
# usage: powershell -File tools\diag-thumb.ps1 -Folder <dir> [-Sizes 96,256] [-Recurse]
#
# For every matching file it asks the Shell for a thumbnail at each size and
# reports NULL (no image), an exception, or the resulting pixel size plus timing.
# Nothing is written to disk; nothing is changed.

param(
    [Parameter(Mandatory = $true)][string]$Folder,
    [int[]]$Sizes = @(96, 256),
    [switch]$Recurse,
    [switch]$ClearCache
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Diagnostics;

public class ThumbDiag {
    [StructLayout(LayoutKind.Sequential)] public struct SIZE { public int cx, cy; }

    [ComImport, Guid("bcc18b79-ba16-442f-80c4-8a59c30c463b"),
     InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItemImageFactory {
        void GetImage(SIZE size, int flags, out IntPtr phbm);
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = false)]
    static extern void SHCreateItemFromParsingName(string path, IntPtr pbc, ref Guid riid,
        [MarshalAs(UnmanagedType.Interface)] out object ppv);

    [DllImport("gdi32.dll")] static extern int GetObject(IntPtr h, int c, ref BITMAP b);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr h);

    [StructLayout(LayoutKind.Sequential)]
    public struct BITMAP {
        public int bmType, bmWidth, bmHeight, bmWidthBytes;
        public short bmPlanes, bmBitsPixel;
        public IntPtr bmBits;
    }

    public static string Probe(string path, int size) {
        try {
            Guid iid = new Guid("bcc18b79-ba16-442f-80c4-8a59c30c463b");
            object o;
            SHCreateItemFromParsingName(path, IntPtr.Zero, ref iid, out o);
            var f = (IShellItemImageFactory)o;

            var sw = Stopwatch.StartNew();
            IntPtr h;
            f.GetImage(new SIZE { cx = size, cy = size }, 0, out h);
            sw.Stop();

            if (h == IntPtr.Zero) return "NULL " + sw.ElapsedMilliseconds + "ms";

            BITMAP b = new BITMAP();
            GetObject(h, Marshal.SizeOf(typeof(BITMAP)), ref b);
            DeleteObject(h);
            return b.bmWidth + "x" + b.bmHeight + " " + sw.ElapsedMilliseconds + "ms";
        } catch (Exception e) {
            return "EX:" + e.GetType().Name + ":" + e.Message;
        }
    }
}
'@

if (-not (Test-Path $Folder)) { throw "folder not found: $Folder" }

if ($ClearCache) {
    Get-Process dllhost -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 600
    Get-ChildItem "$env:LOCALAPPDATA\Microsoft\Windows\Explorer" -Filter 'thumbcache_*.db' -ErrorAction SilentlyContinue |
        ForEach-Object { try { Remove-Item $_.FullName -Force -ErrorAction Stop } catch {} }
    Start-Sleep -Milliseconds 400
    Write-Output "cache cleared"
}

$exts = @('.psd', '.psb', '.ai', '.pdf', '.eps', '.svg',
          '.png', '.jpg', '.jpeg', '.gif', '.bmp', '.tif', '.tiff',
          '.ico', '.heic', '.heif', '.avif', '.jxr', '.wdp',
          '.fbx', '.glb', '.gltf', '.obj', '.stl')

$files = Get-ChildItem -LiteralPath $Folder -File -Recurse:$Recurse -ErrorAction SilentlyContinue |
         Where-Object { $exts -contains $_.Extension.ToLower() }

Write-Output ("files: " + $files.Count)

$header = "{0,-46} {1,8}  " -f 'file', 'MB'
foreach ($s in $Sizes) { $header += ("{0,-16} " -f ("${s}px")) }
Write-Output $header

$failures = 0
foreach ($f in $files) {
    $line = "{0,-46} {1,8}  " -f $f.Name.Substring(0, [Math]::Min(44, $f.Name.Length)),
                                  [Math]::Round($f.Length / 1MB, 1)
    $bad = $false
    foreach ($s in $Sizes) {
        $r = [ThumbDiag]::Probe($f.FullName, $s)
        if ($r.StartsWith('NULL') -or $r.StartsWith('EX:')) { $bad = $true }
        $line += ("{0,-16} " -f $r)
    }
    if ($bad) { $failures++; Write-Output ("! " + $line) }
    else      { Write-Output ("  " + $line) }
}

Write-Output ("failures: " + $failures + " / " + $files.Count)
