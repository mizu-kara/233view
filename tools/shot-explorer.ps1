# shot-explorer.ps1 -- open a folder in Explorer, switch to extra-large icons, capture the window
param(
    [Parameter(Mandatory = $true)][string]$Folder,
    [string]$OutPath = (Join-Path $PSScriptRoot ("..\out\screenshots\explorer-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + ".png")),
    [int]$WaitSeconds = 4
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Text;

public class ExpCap {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);

    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr p);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int cmd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr hWnd);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out RECT val, int size);

    public static List<IntPtr> ExplorerWindows()
    {
        var found = new List<IntPtr>();
        EnumWindows((h, p) => {
            if (!IsWindowVisible(h)) return true;
            var sb = new StringBuilder(256);
            GetClassNameW(h, sb, sb.Capacity);
            if (sb.ToString() == "CabinetWClass") found.Add(h);
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static string Title(IntPtr h) {
        var sb = new StringBuilder(512);
        GetWindowTextW(h, sb, sb.Capacity);
        return sb.ToString();
    }

    public static Bitmap Grab(IntPtr hwnd)
    {
        RECT r = new RECT();
        if (DwmGetWindowAttribute(hwnd, 9, out r, Marshal.SizeOf(typeof(RECT))) != 0 || r.Right <= r.Left)
            throw new Exception("cannot measure window");
        int w = r.Right - r.Left, h = r.Bottom - r.Top;
        Bitmap bmp = new Bitmap(w, h);
        using (Graphics g = Graphics.FromImage(bmp)) {
            IntPtr hdc = g.GetHdc();
            PrintWindow(hwnd, hdc, 2);
            g.ReleaseHdc(hdc);
        }
        return bmp;
    }
}
'@

$shell = New-Object -ComObject Shell.Application
$shell.Open($Folder)
Start-Sleep -Seconds $WaitSeconds

$name = Split-Path -Leaf $Folder
$wins = [ExpCap]::ExplorerWindows()
"found $($wins.Count) explorer windows"
$target = [IntPtr]::Zero
foreach ($h in $wins) {
    $t = [ExpCap]::Title($h)
    "  - $t"
    # 精确前缀匹配：避免 explorer-demo 误命中 explorer-demo2
    if ($t -eq $name -or $t.StartsWith("$name -") -or $t.StartsWith("$name  -")) {
        $target = $h
    }
}
if ($target -eq [IntPtr]::Zero -and $wins.Count -gt 0) { $target = $wins[0] }
if ($target -eq [IntPtr]::Zero) { throw "no CabinetWClass window found" }

[ExpCap]::ShowWindow($target, 9) | Out-Null
# 用 WScript.Shell.AppActivate 抢焦点，SetForegroundWindow 常被前台锁定策略挡住
try {
    $wsh = New-Object -ComObject WScript.Shell
    $title = [ExpCap]::Title($target)
    if ($title) { $wsh.AppActivate($title) | Out-Null }
} catch { }
[ExpCap]::SetForegroundWindow($target) | Out-Null
[ExpCap]::BringWindowToTop($target) | Out-Null
Start-Sleep -Milliseconds 1200

# Ctrl+Shift+1 = 超大图标(256px)
[System.Windows.Forms.SendKeys]::SendWait("^+1")
Start-Sleep -Seconds 2
# 再发一次，防止第一次被前面的动画吞掉
try { (New-Object -ComObject WScript.Shell).AppActivate([ExpCap]::Title($target)) | Out-Null } catch { }
[System.Windows.Forms.SendKeys]::SendWait("^+1")
Start-Sleep -Seconds 6

$bmp = [ExpCap]::Grab($target)
$dir = Split-Path -Parent $OutPath
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
$bmp.Save($OutPath, [System.Drawing.Imaging.ImageFormat]::Png)
$w = $bmp.Width; $h = $bmp.Height
$bmp.Dispose()
Write-Output ("saved " + $OutPath + " (" + $w + "x" + $h + ")")
