# shot-window.ps1 -- capture one top-level window of a process by title substring
#
# 233View 的设置页是独立顶层窗口，主窗口句柄抓不到它，所以这里用 EnumWindows 找。
# 用法：
#   powershell -File tools/shot-window.ps1 -OutPath out\settings\01.png -ProcessName 233View -TitleLike '设置'
param(
    [string]$OutPath = (Join-Path $PSScriptRoot ("..\out\screenshots\window-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + ".png")),
    [string]$ProcessName = '233View',
    [string]$TitleLike = '设置',
    [int]$WaitSeconds = 1
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Text;

public class WinFind {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);

    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetWindowDC(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr hWnd, IntPtr hDC);
    [DllImport("gdi32.dll")] public static extern bool BitBlt(IntPtr d, int x, int y, int w, int h, IntPtr s, int sx, int sy, int rop);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT v, int size);

    public static IntPtr Find(uint pid, string titleLike)
    {
        IntPtr found = IntPtr.Zero;
        EnumWindows((h, p) => {
            uint wpid;
            GetWindowThreadProcessId(h, out wpid);
            if (wpid != pid || !IsWindowVisible(h)) return true;
            var sb = new StringBuilder(512);
            GetWindowTextW(h, sb, sb.Capacity);
            if (sb.ToString().IndexOf(titleLike, StringComparison.OrdinalIgnoreCase) >= 0) { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    static bool IsFlat(Bitmap bmp)
    {
        int w = bmp.Width, h = bmp.Height;
        int sx = Math.Max(1, w / 16), sy = Math.Max(1, h / 16);
        Color first = bmp.GetPixel(0, 0);
        for (int y = 0; y < h; y += sy)
            for (int x = 0; x < w; x += sx)
                if (bmp.GetPixel(x, y) != first) return false;
        return true;
    }

    public static Bitmap Capture(IntPtr hwnd)
    {
        RECT r = new RECT();
        if (DwmGetWindowAttribute(hwnd, 9, out r, Marshal.SizeOf(typeof(RECT))) != 0)
            GetWindowRect(hwnd, out r);
        int w = r.Right - r.Left, h = r.Bottom - r.Top;
        if (w <= 0 || h <= 0) throw new Exception("bad window size");

        Bitmap bmp = new Bitmap(w, h);
        using (Graphics g = Graphics.FromImage(bmp)) {
            IntPtr hdc = g.GetHdc();
            PrintWindow(hwnd, hdc, 0x00000002);
            g.ReleaseHdc(hdc);
        }
        if (!IsFlat(bmp)) return bmp;

        SetForegroundWindow(hwnd);
        System.Threading.Thread.Sleep(600);
        bmp.Dispose();
        GetWindowRect(hwnd, out r);
        w = r.Right - r.Left; h = r.Bottom - r.Top;
        bmp = new Bitmap(w, h);
        using (Graphics g = Graphics.FromImage(bmp)) {
            IntPtr dst = g.GetHdc();
            IntPtr src = GetWindowDC(hwnd);
            BitBlt(dst, 0, 0, w, h, src, 0, 0, 0x00CC0020);
            ReleaseDC(hwnd, src);
            g.ReleaseHdc(dst);
        }
        return bmp;
    }
}
'@

Start-Sleep -Seconds $WaitSeconds

$proc = Get-Process -Name $ProcessName -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { throw "process $ProcessName not running" }

$hwnd = [WinFind]::Find([uint32]$proc.Id, $TitleLike)
if ($hwnd -eq [IntPtr]::Zero) { throw "no window titled like '$TitleLike' in pid $($proc.Id)" }

$bmp = [WinFind]::Capture($hwnd)
$dir = Split-Path -Parent $OutPath
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
$bmp.Save($OutPath, [System.Drawing.Imaging.ImageFormat]::Png)
$w = $bmp.Width; $h = $bmp.Height
$bmp.Dispose()
Write-Output ("saved " + $OutPath + " (" + $w + "x" + $h + ")")
