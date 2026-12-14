@echo off
setlocal
cd /d "%~dp0"

if not exist build mkdir build

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs

set "VSPATH="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :novs

call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :novs

rc /nologo /I res /fo build\app.res res\app.rc
if errorlevel 1 goto :fail

set "COMMON=/nologo /std:c++20 /GL /Gy /Gw /GR- /GF /MT /W4 /EHsc /DUNICODE /D_UNICODE /source-charset:utf-8"
set "INC=/I third_party\xxhash /Fo:build\ /Fd:build\HashTool.pdb"

rem UI, config and algorithm selection favor size; hash hot paths stay /O2.
cl %COMMON% /O1 %INC% /c src\main.cpp src\config.cpp src\hash.cpp src\cng.cpp
if errorlevel 1 goto :fail

cl %COMMON% /O2 %INC% /c src\digest.cpp src\worker.cpp third_party\xxhash\xxhash.c
if errorlevel 1 goto :fail

link /nologo /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:build\HashTool.exe ^
    build\main.obj build\config.obj build\hash.obj build\digest.obj build\cng.obj build\worker.obj build\xxhash.obj ^
    build\app.res advapi32.lib bcrypt.lib comdlg32.lib dwmapi.lib gdiplus.lib ole32.lib shell32.lib user32.lib gdi32.lib
if errorlevel 1 goto :fail

echo.
echo Build OK
for %%f in (build\HashTool.exe) do echo Size: %%~zf bytes
exit /b 0

:novs
echo ERROR: Visual Studio C++ tools not found.
exit /b 1

:fail
echo Build failed.
exit /b 1
