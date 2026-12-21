@echo off
rem Builds build\FluffyJSON.asi (a Kerosene addon) with MSVC.
rem Needs Visual Studio 2019/2022 with "Desktop development with C++" (x64 tools + Windows SDK),
rem or an x64 Native Tools Command Prompt. The addon header is vendored in third_party\kerosene,
rem so no Kerosene or ViceHook checkout is needed for this skeleton.
setlocal
cd /d "%~dp0"
echo %CMDCMDLINE% | findstr /I /C:"/c " >nul && set "PAUSE_AT_END=1"

where cl >nul 2>&1 && goto have_cl
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vswhere
rem Delayed expansion (!VSWHERE!) keeps the "Program Files (x86)" path from breaking the command line.
setlocal EnableDelayedExpansion
for /f "usebackq delims=" %%I in (`""!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"`) do if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
endlocal & set "VCVARS=%VCVARS%"
:no_vswhere
if not defined VCVARS (echo Visual Studio's C++ compiler was not found: install "Desktop development with C++", or run this from an x64 Native Tools prompt. & goto fail)
call "%VCVARS%" >nul
where cl >nul 2>&1 || (echo cl.exe is still not available. & goto fail)
:have_cl

if not exist build\mods mkdir build\mods
if not exist build\scripts mkdir build\scripts
cl /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS ^
   /I"third_party\kerosene" src\main.cpp /Fo:build\ /Fe:build\mods\FluffyJSON.asi /link /NOLOGO
if errorlevel 1 goto fail
rem cl writes the import library and object next to the output; they are build by-products.
del build\main.obj build\mods\FluffyJSON.exp build\mods\FluffyJSON.lib 2>nul
copy /Y vise\fluffyjson_bodyhair.luau build\scripts\fluffyjson_bodyhair.luau >nul
if errorlevel 1 goto fail
echo Built drag-and-drop package in build\ (mods\FluffyJSON.asi + scripts\fluffyjson_bodyhair.luau)
goto done
:fail
echo Build stopped.
set "FAILED=1"
:done
if defined PAUSE_AT_END pause
if defined FAILED exit /b 1
exit /b 0
