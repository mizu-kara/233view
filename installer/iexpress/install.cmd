@echo off
setlocal EnableExtensions
cd /d "%~dp0"
title 233VIEW Setup
echo.
echo  233VIEW installer
echo  Installing for the current user, no administrator rights required.
echo.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -Payload "%~dp0payload.zip" -Target "%LOCALAPPDATA%\Programs\233View"
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" goto failed
echo  Installation completed. You can close this window.
echo.
if not defined V233_NO_PAUSE timeout /t 4 >nul
exit /b 0
:failed
echo  Installation FAILED. Error code: %RC%
echo.
if not defined V233_NO_PAUSE pause
exit /b %RC%
