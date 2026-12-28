# screenshot.ps1 -- capture a window's own content via PrintWindow (z-order independent)
param(
    [string]$OutPath = (Join-Path $PSScriptRoot ("..\out\screenshots\viewer-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + ".png")),
    [string]$ProcessName = '233View',
    [int]$WaitSeconds = 1
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;

public class WinCap {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT lpRect);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBlt, uint nFlags);
    [DllImport("user32.dll")] public static extern IntPtr GetWindowDC(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr hWnd, IntPtr hDC);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("gdi32.dll")] public static extern bool BitBlt(IntPtr hdcDst, int x, int y, int w,
        int h, IntPtr hdcSrc, int sx, int sy, int rop);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out RECT val, int size);

    public const uint PW_RENDERFULLCONTENT = 0x00000002;
    public const int SRCCOPY = 0x00CC0020;

    static bool IsFlat(Bitmap bmp)
    {
        int w = bmp.Width, h = bmp.Height;
        int stepX = Math.Max(1, w / 16), stepY = Math.Max(1, h / 16);
        Color first = bmp.GetPixel(0, 0);
        for (int y = 0; y < h; y += stepY)
            for (int x = 0; x < w; x += stepX)
                if (bmp.GetPixel(x, y) != first) return false;
        return true;
    }

    // PrintWindow works for framed windows even when occluded, but returns
    // garbage for frameless ones. Fall back to a screen BitBlt in that case.
    public static Bitmap Capture(IntPtr hwnd, out bool blank)
    {
        RECT r = new RECT();
        if (DwmGetWindowAttribute(hwnd, 9, out r, Marshal.SizeOf(typeof(RECT))) != 0)
            GetWindowRect(hwnd, out r);

        int w = r.Right - r.Left;
        int h = r.Bottom - r.Top;
        if (w <= 0 || h <= 0) throw new Exception("bad window size " + w + "x" + h);

        Bitmap bmp = new Bitmap(w, h);
        using (Graphics g = Graphics.FromImage(bmp))
        {
            IntPtr hdc = g.GetHdc();
            PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT);
            g.ReleaseHdc(hdc);
        }

        blank = IsFlat(bmp);
        if (!blank) return bmp;

        // 退路：把窗口提到前台后直接从窗口 DC 位块传送
        SetForegroundWindow(hwnd);
        System.Threading.Thread.Sleep(700);
        GetWindowRect(hwnd, out r);
        w = r.Right - r.Left;
        h = r.Bottom - r.Top;
        bmp.Dispose();
        bmp = new Bitmap(w, h);
        using (Graphics g = Graphics.FromImage(bmp))
        {
            IntPtr dst = g.GetHdc();
            IntPtr src = GetWindowDC(hwnd);
            BitBlt(dst, 0, 0, w, h, src, 0, 0, SRCCOPY);
            ReleaseDC(hwnd, src);
            g.ReleaseHdc(dst);
        }
        blank = IsFlat(bmp);
        return bmp;
    }
}
'@

Start-Sleep -Seconds $WaitSeconds

$proc = Get-Process -Name $ProcessName -ErrorAction SilentlyContinue |
        Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { throw "no main window found for $ProcessName" }

$blank = $false
$bmp = [WinCap]::Capture($proc.MainWindowHandle, [ref]$blank)

$dir = Split-Path -Parent $OutPath
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
$bmp.Save($OutPath, [System.Drawing.Imaging.ImageFormat]::Png)
$w = $bmp.Width; $h = $bmp.Height
$bmp.Dispose()

Write-Output ("saved " + $OutPath + " (" + $w + "x" + $h + ") blank=" + $blank)
