@echo off
setlocal
title Alignment Solver Build

cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs

set "VSINSTALL="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL goto :novs

echo [Alignment Solver] Loading MSVC environment...
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] vcvars64.bat failed.
    pause
    exit /b 1
)

echo [Alignment Solver] Building...
cmake --build build-msvc --clean-first --config Release --parallel
if errorlevel 1 (
    echo [ERROR] Build failed.
    pause
    exit /b 1
)

echo [Alignment Solver] Build succeeded.
pause
exit /b 0

:novs
echo [ERROR] Visual Studio with the C++ tools was not found.
pause
exit /b 1
