@echo off
setlocal
rem MSVC can't handle very long folder paths. If this folder's path is long (over ~80 chars),
rem build through a short junction that points here; otherwise build in place.
set "SRC=%~dp0"
set "SRC=%SRC:~0,-1%"
set "J=%SRC%"
if not "%SRC:~80,1%"=="" (
    set "J=%LOCALAPPDATA%\VoxDeckSrc"
    if exist "%LOCALAPPDATA%\VoxDeckSrc" rmdir "%LOCALAPPDATA%\VoxDeckSrc" 2>nul
    mklink /J "%LOCALAPPDATA%\VoxDeckSrc" "%SRC%" >nul || (echo Could not create junction & exit /b 1)
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%TEMP%\voxdeck_vspath.txt"
set /p VSPATH=<"%TEMP%\voxdeck_vspath.txt"
if not defined VSPATH (echo Visual Studio Build Tools not found & exit /b 1)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"

cd /d "%J%"
if not exist build\build.ninja cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build build --config Release || exit /b 1
copy /y "build\VoxDeck_artefacts\Release\VoxDeck.exe" "VoxDeck.exe" >nul 2>nul || echo NOTE: VoxDeck.exe is running, so it wasn't updated. Close VoxDeck and run build.bat again.
echo BUILD OK
