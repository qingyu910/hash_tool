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

cl /nologo /std:c++20 /O2 /GL /MT /W4 /EHsc /DUNICODE /D_UNICODE /source-charset:utf-8 ^
    /I third_party\xxhash /Fo:build\ /Fd:build\HashTool.pdb ^
    src\main.cpp src\config.cpp src\hash.cpp src\digest.cpp src\cng.cpp src\worker.cpp third_party\xxhash\xxhash.c ^
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:build\HashTool.exe ^
    build\app.res advapi32.lib bcrypt.lib comctl32.lib comdlg32.lib dwmapi.lib gdiplus.lib ole32.lib shell32.lib user32.lib gdi32.lib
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
