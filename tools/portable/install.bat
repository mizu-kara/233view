@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo == 233VIEW portable install (user-level, no admin) ==
echo.

echo [1/3] registering Explorer thumbnail extension (HKCU, no admin)...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0register-thumb.ps1" -Dll "%~dp0233View.Thumb.dll"
if errorlevel 1 (
    echo     registration FAILED - previews will not show. Save the output above for diagnosis.
) else (
    echo     done: PSD/PSB/AI/PDF/EPS/SVG + common bitmaps get real previews in Explorer.
)

echo.
echo [2/3] optional: hide the system type badge overlay...
echo     Side effect: hides type badges for ALL file types in Explorer,
echo     and needs an Explorer restart to become visible.
echo     uninstall.bat will restore the previous value automatically.
choice /c YN /n /m "Hide system type badges? [Y/N] "
if errorlevel 2 goto skipoverlay
if not exist "%LOCALAPPDATA%\233View" mkdir "%LOCALAPPDATA%\233View" >nul 2>nul
reg query "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay > "%LOCALAPPDATA%\233View\showtype-restore.txt" 2>nul
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay /t REG_DWORD /d 0 /f >nul
echo     set.
choice /c YN /n /m "Restart Explorer now? All open folder windows will close. [Y/N] "
if errorlevel 2 goto skipoverlay
taskkill /f /im explorer.exe >nul 2>nul
start "" explorer.exe
:skipoverlay

echo.
echo [3/3] done. Edit branding.ini to customize the About page, then run 233View.exe.
choice /c YN /n /m "Launch 233VIEW now? [Y/N] "
if errorlevel 2 goto end
start "" "233View.exe"
:end
endlocal
