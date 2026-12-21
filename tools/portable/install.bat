@echo off
setlocal EnableExtensions
cd /d "%~dp0"

echo == 233VIEW portable install (user-level, no admin) ==
echo.

echo [1/3] registering Explorer thumbnail extension (HKCU, no admin)...
set "THUMB_DLL=%~dp0233View.Thumb.dll"
for %%i in ("%THUMB_DLL%") do set "THUMB_DLL=%%~fi"
set "NEW_BUILD=unknown"
set "PORTABLE_VERSION_FILE=%~dp0version.txt"
if exist "%PORTABLE_VERSION_FILE%" for /f "tokens=1,2 delims==" %%a in ('findstr /b "Build=" "%PORTABLE_VERSION_FILE%" 2^>nul') do if not "%%b"=="" set "NEW_BUILD=%%b"
for %%i in ("%~dp0.") do set "PORTABLE_DIR=%%~fi"
set "PORTABLE_STATE_KEY=%PORTABLE_DIR::=_%"
set "PORTABLE_STATE_KEY=%PORTABLE_STATE_KEY:\=_%"
set "PORTABLE_STATE_KEY=%PORTABLE_STATE_KEY:/=_%"
set "PORTABLE_STATE=%LOCALAPPDATA%\233View\portable-%PORTABLE_STATE_KEY%.txt"
set "HAS_MIGRATION_MARKER=0"
if exist "%PORTABLE_STATE%" for /f "tokens=1,* delims==" %%a in ('findstr /b /c:"Migration=package-icon-badge-v3" "%PORTABLE_STATE%" 2^>nul') do set "HAS_MIGRATION_MARKER=1"

rem The cache migration is tied to the stable marker, not to a build date.
rem A missing or zero build id therefore cannot silently disable the refresh.
set "CLEAR_ARG="
if "%HAS_MIGRATION_MARKER%"=="0" set "CLEAR_ARG=-ClearThumbnailCache"

if not exist "%LOCALAPPDATA%\233View" mkdir "%LOCALAPPDATA%\233View" >nul 2>nul
if not exist "%LOCALAPPDATA%\233View" goto statepreparationfailed
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0register-thumb.ps1" -Dll "%THUMB_DLL%" %CLEAR_ARG%
if errorlevel 1 goto registrationfailed
call :saveportablestate
if errorlevel 1 goto statesavefailed
echo     done: PSD/PSB/AI/PDF/EPS/SVG + common bitmaps get real previews in Explorer.
goto registrationcomplete

:registrationfailed
echo     registration FAILED - previews will not show. Save the output above for diagnosis.
goto registrationcomplete

:statesavefailed
echo     warning: could not save portable build state; next install will repeat the migration.
goto registrationcomplete

:statepreparationfailed
echo     cannot create the state directory; registration and cache migration were skipped.
goto registrationcomplete

:registrationcomplete

echo.
echo [2/3] optional: hide the system type badge overlay...
echo     Side effect: hides type badges for ALL file types in Explorer,
echo     and needs an Explorer restart to become visible.
echo     uninstall.bat will restore the previous value automatically.
choice /c YN /n /m "Hide system type badges? [Y/N] "
if errorlevel 2 goto afteroverlay
call :hideoverlay
goto skipoverlay

:hideoverlay
if not exist "%LOCALAPPDATA%\233View\showtype-restore.txt" (
    if not exist "%LOCALAPPDATA%\233View" mkdir "%LOCALAPPDATA%\233View" >nul 2>nul
    reg query "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay > "%LOCALAPPDATA%\233View\showtype-restore.tmp" 2>nul
    if errorlevel 1 (
        call :saveoverlayabsent
    ) else (
        call :saveoverlay
    )
)
del "%LOCALAPPDATA%\233View\showtype-restore.tmp" >nul 2>nul
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ShowTypeOverlay /t REG_DWORD /d 0 /f >nul
echo     set.
choice /c YN /n /m "Restart Explorer now? All open folder windows will close. [Y/N] "
if errorlevel 2 exit /b 0
taskkill /f /im explorer.exe >nul 2>nul
start "" explorer.exe
exit /b 0

:afteroverlay
:skipoverlay

echo.
echo [3/3] done. Edit branding.ini to customize the About page, then run 233View.exe.
choice /c YN /n /m "Launch 233VIEW now? [Y/N] "
if errorlevel 2 goto end
start "" "233View.exe"
:end
endlocal
goto :eof

:saveoverlay
set "OVERLAY_ORIGINAL="
for /f "tokens=3" %%v in ('findstr /i "ShowTypeOverlay" "%LOCALAPPDATA%\233View\showtype-restore.tmp"') do set "OVERLAY_ORIGINAL=%%v"
>"%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" echo Managed=1
>>"%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" echo HadValue=1
if defined OVERLAY_ORIGINAL >>"%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" echo Original=%OVERLAY_ORIGINAL%
move /y "%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul
exit /b 0

:saveoverlayabsent
>"%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" echo Managed=1
>>"%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" echo HadValue=0
move /y "%LOCALAPPDATA%\233View\showtype-restore.txt.tmp" "%LOCALAPPDATA%\233View\showtype-restore.txt" >nul
exit /b 0

:saveportablestate
set "STATE_TMP=%PORTABLE_STATE%.tmp"
>"%STATE_TMP%" echo Build=%NEW_BUILD%
if errorlevel 1 goto saveportablestate_failed
>>"%STATE_TMP%" echo Migration=package-icon-badge-v3
if errorlevel 1 goto saveportablestate_failed
move /y "%STATE_TMP%" "%PORTABLE_STATE%" >nul
if errorlevel 1 goto saveportablestate_failed
exit /b 0

:saveportablestate_failed
del "%STATE_TMP%" >nul 2>nul
exit /b 1
