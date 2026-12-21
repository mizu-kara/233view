@echo off
setlocal EnableExtensions
cd /d "%~dp0"
set "QUIET=0"
for %%A in (%*) do (
    if /i "%%~A"=="-Silent" set "QUIET=1"
    if /i "%%~A"=="/SILENT" set "QUIET=1"
)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall.ps1" %*
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
    echo.
    echo Uninstall failed or was cancelled. Error code: %RC%
    if "%QUIET%"=="0" pause
    exit /b %RC%
)
echo.
echo Uninstall completed.
(goto) 2>nul & rd /s /q "%~dp0"
exit /b 0
