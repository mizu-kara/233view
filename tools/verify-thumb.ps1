# verify-thumb.ps1 — 验证资源管理器能否为指定文件生成缩略图
# 用法: .\verify-thumb.ps1 -Path C:\path\to\file.psd [-Save out.png]
param(
    [Parameter(Mandatory = $true)][string]$Path,
    [string]$Save = ''
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

if (-not ('V233.Thumb' -as [type])) {
    Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;

namespace V233
{
    [StructLayout(LayoutKind.Sequential)]
    public struct SIZE { public int cx; public int cy; public SIZE(int c, int y) { cx = c; cy = y; } }

    [ComImport, Guid("bcc18b79-ba16-442f-80c4-8a59c30c463b"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItemImageFactory
    {
        void GetImage(SIZE size, int flags, out IntPtr phbm);
    }

    [ComImport, Guid("43826d1e-e718-42ee-bc55-a1e261c37bfe"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItem { }

    [Flags]
    public enum SIIGBF : int
    {
        RESIZETOFIT = 0x00,
        BIGGERSIZEOK = 0x01,
        MEMORYONLY = 0x02,
        ICONONLY = 0x04,
        THUMBNAILONLY = 0x08,
        INCACHEONLY = 0x10,
        CROPTOSQUARE = 0x20,
        WIDETHUMBNAILS = 0x40
    }

    public static class ShellThumb
    {
        [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = false)]
        static extern void SHCreateItemFromParsingName(string path, IntPtr pbc, ref Guid riid,
            [MarshalAs(UnmanagedType.Interface)] out object shellItem);

        [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr hObject);

        public static Bitmap Get(string path, int size, bool thumbnailOnly)
        {
            Guid iid = typeof(IShellItemImageFactory).GUID;
            object obj;
            SHCreateItemFromParsingName(path, IntPtr.Zero, ref iid, out obj);
            var factory = (IShellItemImageFactory)obj;
            IntPtr hbm;
            int flags = (int)(thumbnailOnly ? SIIGBF.THUMBNAILONLY : SIIGBF.RESIZETOFIT);
            factory.GetImage(new SIZE(size, size), flags, out hbm);
            if (hbm == IntPtr.Zero) throw new Exception("no bitmap returned");
            try { return Bitmap.FromHbitmap(hbm); }
            finally { DeleteObject(hbm); }
        }
    }
}
'@
}

$resolved = (Resolve-Path -LiteralPath $Path).Path
$info = Get-Item -LiteralPath $resolved
"{0}  ({1:N0} bytes)" -f $info.Name, $info.Length

foreach ($size in 96, 256) {
    try {
        $bmp = [V233.ShellThumb]::Get($resolved, $size, $true)
        "  size={0,4} -> OK {1}x{2}  pixel(center)={3}" -f $size, $bmp.Width, $bmp.Height,
            $bmp.GetPixel([int]($bmp.Width / 2), [int]($bmp.Height / 2)).ToString()
        if ($Save) {
            $out = if ($size -eq 256) { $Save } else { [IO.Path]::ChangeExtension($Save, ".$size.png") }
            $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
            "         saved -> $out"
        }
        $bmp.Dispose()
    } catch {
        "  size={0,4} -> FAILED: {1}" -f $size, $_.Exception.Message
    }
}
