@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo == 233VIEW portable uninstall ==
echo.

echo [1/4] unregistering thumbnail extension...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0register-thumb.ps1" -Dll "%~dp0233View.Thumb.dll" -Unregister
echo.

echo [2/4] closing Explorer COM surrogates that still hold the DLL...
powershell -NoProfile -Command "Get-Process dllhost -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Modules | Where-Object ModuleName -like '*View.Thumb*') { Stop-Process -Id $_.Id -Force } } catch {} }"
echo     done.

echo.
echo [3/4] restoring the type badge overlay (if install.bat changed it)...
if exist "%LOCALAPPDATA%\233View\showtype-restore.txt" (
    for /f "tokens=3" %%v in ('findstr /i "ShowTypeOverlay" "%LOCALAPPDATA%\233View\showtype-restore.txt" 2^>nul') do (
        reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay /t REG_DWORD /d %%v /f >nul
        echo     restored to %%v
        goto restoredone
    )
)
reg delete "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay /f >nul 2>nul
echo     value removed (it was not set before install).
:restoredone
del "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul 2>nul

echo.
echo [4/4] user data...
choice /c YN /n /m "Delete settings and cache (%APPDATA%\233View and %LOCALAPPDATA%\233View)? [Y/N] "
if errorlevel 2 goto keepdata
rmdir /s /q "%LOCALAPPDATA%\233View" 2>nul
rmdir /s /q "%APPDATA%\233View" 2>nul
echo     deleted.
goto askdir
:keepdata
echo     kept.

:askdir
echo.
choice /c YN /n /m "Delete this program folder itself? [Y/N] "
if errorlevel 2 goto end
(goto) 2>nul & rd /s /q "%~dp0"
exit /b

:end
endlocal
