@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo == 233VIEW portable uninstall ==
echo.

echo [1/4] unregistering thumbnail extension...
set "THUMB_DLL=%~dp0233View.Thumb.dll"
for %%i in ("%~dp0233View.Thumb.dll") do set "THUMB_DLL=%%~fi"
set "OLD_THUMB_DLL="
for %%i in ("%~dp0.") do set "PORTABLE_DIR=%%~fi"
set "PORTABLE_STATE_KEY=%PORTABLE_DIR::=_%"
set "PORTABLE_STATE_KEY=%PORTABLE_STATE_KEY:\=_%"
set "PORTABLE_STATE_KEY=%PORTABLE_STATE_KEY:/=_%"
set "PORTABLE_STATE=%LOCALAPPDATA%\233View\portable-%PORTABLE_STATE_KEY%.txt"
set "OLD_DLL_KEY="
set "OLD_STATE="
set "UNREGISTER_OK=0"
for /f "tokens=2,*" %%a in ('reg query "HKCU\Software\Classes\CLSID\{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}\InprocServer32" /ve 2^>nul ^| findstr /i REG_SZ') do set "OLD_THUMB_DLL=%%b"
if defined OLD_THUMB_DLL for %%i in ("%OLD_THUMB_DLL%") do set "OLD_THUMB_DLL=%%~fi"
set "OLD_DLL_KEY=%OLD_THUMB_DLL::=_%"
set "OLD_DLL_KEY=%OLD_DLL_KEY:\=_%"
set "OLD_DLL_KEY=%OLD_DLL_KEY:/=_%"
if defined OLD_THUMB_DLL set "OLD_STATE=%LOCALAPPDATA%\233View\portable-%OLD_DLL_KEY%.txt"
if not exist "%PORTABLE_STATE%" if exist "%OLD_STATE%" set "PORTABLE_STATE=%OLD_STATE%"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0register-thumb.ps1" -Dll "%THUMB_DLL%" -Unregister
if errorlevel 1 goto unregisterfailed
set "UNREGISTER_OK=1"
if exist "%PORTABLE_STATE%" del "%PORTABLE_STATE%" >nul 2>nul
if /i not "%OLD_STATE%"=="%PORTABLE_STATE%" if exist "%OLD_STATE%" del "%OLD_STATE%" >nul 2>nul
goto unregistercomplete
:unregisterfailed
set "UNREGISTER_OK=0"
echo     unregister FAILED; keeping portable state so a retry can locate it.
:unregistercomplete
echo.

echo [2/4] closing Explorer COM surrogates that still hold the DLL...
powershell -NoProfile -Command "Get-Process dllhost -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Modules | Where-Object ModuleName -like '*View.Thumb*') { Stop-Process -Id $_.Id -Force } } catch {} }"
echo     done.
echo.

echo [3/4] restoring the type badge overlay (if install.bat changed it)...
if not exist "%LOCALAPPDATA%\233View\showtype-restore.txt" goto keepoverlay
findstr /b /c:"Managed=1" "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul 2>nul
if errorlevel 1 goto keepoverlay
findstr /b /c:"HadValue=1" "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul 2>nul
if errorlevel 1 goto removeoverlay
call :restoreoverlay
if errorlevel 1 goto keepoverlay
goto restoredone
:removeoverlay
reg delete "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay /f >nul 2>nul
if errorlevel 1 goto keepoverlay
echo     removed (the value was absent before installation).
goto restoredone
:restoredone
del "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul 2>nul
del "%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" >nul 2>nul
goto overlaydone
:keepoverlay
echo     no managed snapshot; leaving the system setting unchanged.
:overlaydone

echo.
echo [4/4] user data...
choice /c YN /n /m "Delete settings and cache (%APPDATA%\233View and %LOCALAPPDATA%\233View)? [Y/N] "
if errorlevel 2 goto keepdata
if not "%UNREGISTER_OK%"=="1" goto keepdata
if exist "%OLD_STATE%" if /i not "%OLD_STATE%"=="%PORTABLE_STATE%" del "%OLD_STATE%" >nul 2>nul
if exist "%PORTABLE_STATE%" del "%PORTABLE_STATE%" >nul 2>nul
if exist "%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" del "%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" >nul 2>nul
if exist "%LOCALAPPDATA%\233View\showtype-restore.txt" del "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul 2>nul
rmdir /s /q "%LOCALAPPDATA%\233View" 2>nul
rmdir /s /q "%LOCALAPPDATA%\cache\233View" 2>nul
rmdir /s /q "%APPDATA%\233View" 2>nul
echo     deleted.
goto askdir
:keepdata
if not "%UNREGISTER_OK%"=="1" (
    echo     kept because the handler is still registered; retry uninstall after resolving registration.
) else (
    echo     kept.
)
:askdir
if not "%UNREGISTER_OK%"=="1" goto end
echo.
choice /c YN /n /m "Delete this program folder itself? [Y/N] "
if errorlevel 2 goto end
(goto) 2>nul & rd /s /q "%~dp0"
exit /b
:end
endlocal
goto :eof

:restoreoverlay
set "OVERLAY_VALUE="
for /f "tokens=2 delims==" %%v in ('findstr /b /c:"Original=" "%LOCALAPPDATA%\233View\showtype-restore.txt" 2^>nul') do set "OVERLAY_VALUE=%%v"
if not defined OVERLAY_VALUE exit /b 1
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay /t REG_DWORD /d %OVERLAY_VALUE% /f >nul
if errorlevel 1 exit /b 1
echo     restored to %OVERLAY_VALUE%
exit /b 0
