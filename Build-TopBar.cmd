@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%v in ( `"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath` ) do set "VSROOT=%%v"
if not defined VSROOT exit /b 1
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
set "VSLANG=1033"
cmake -S . -B build-topbar -G Ninja -DCMAKE_BUILD_TYPE=Release -DV233_BUILD_APP=OFF || exit /b 1
cmake --build build-topbar --target 233ViewThumb thumb_package_logo_match_test --parallel 6 || exit /b 1
ctest --test-dir build-topbar --output-on-failure || exit /b 1
cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /MT /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo:build-topbar\refresh-topbar.obj /Fe:build-topbar\RefreshThumbs.exe tools\refresh-topbar.cpp /link ole32.lib shell32.lib uuid.lib advapi32.lib || exit /b 1
echo Output: build-topbar\233View.Thumb.dll and build-topbar\RefreshThumbs.exe
endlocal
