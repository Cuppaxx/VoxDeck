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
set "CMAKEBIN=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"

rem ---- 32-bit plugin bridge (VoxDeckBridge32.exe): its own x86 build in build32\ (x86 compiler, separate environment)
set "B32="
setlocal
call "%VSPATH%\VC\Auxiliary\Build\vcvarsamd64_x86.bat" >nul
set "PATH=%CMAKEBIN%;%PATH%"
cd /d "%J%"
set "OK32=1"
if not exist build32\build.ninja cmake -S . -B build32 -G Ninja -DCMAKE_BUILD_TYPE=Release || set "OK32="
if defined OK32 cmake --build build32 --config Release || set "OK32="
endlocal & set "B32=%OK32%"
if not defined B32 echo WARNING: the 32-bit plugin bridge (VoxDeckBridge32.exe) didn't build - 32-bit plugins won't load.

rem ---- VoxDeck (x64) + VoxDeckBridge64.exe (sandbox)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=%CMAKEBIN%;%PATH%"

cd /d "%J%"
if not exist build\build.ninja cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build build --config Release || exit /b 1
copy /y "build\VoxDeck_artefacts\Release\VoxDeck.exe" "VoxDeck.exe" >nul 2>nul || echo NOTE: VoxDeck.exe is running, so it wasn't updated. Close VoxDeck and run build.bat again.
rem the bridge helpers sit next to VoxDeck.exe (both the copy here and the one in build\ that --selftest uses)
set "BR32=build32\VoxDeckBridge32_artefacts\Release\VoxDeckBridge32.exe"
if exist "%BR32%" copy /y "%BR32%" "build\VoxDeck_artefacts\Release\VoxDeckBridge32.exe" >nul 2>nul
if exist "%BR32%" copy /y "%BR32%" "VoxDeckBridge32.exe" >nul 2>nul || echo NOTE: a VoxDeckBridge32.exe is running, so it wasn't updated. Close VoxDeck and run build.bat again.
copy /y "build\VoxDeck_artefacts\Release\VoxDeckBridge64.exe" "VoxDeckBridge64.exe" >nul 2>nul || echo NOTE: a VoxDeckBridge64.exe is running, so it wasn't updated.
rem ONNX Runtime (stem separator) sits next to VoxDeck.exe too; the build copies it into build\ itself
for %%D in (onnxruntime.dll onnxruntime_providers_shared.dll) do (
    fc /b "libs\onnxruntime\lib\%%D" "%%D" >nul 2>nul || copy /y "libs\onnxruntime\lib\%%D" "%%D" >nul 2>nul || echo NOTE: %%D is in use by a running VoxDeck, so it wasn't updated.
)
echo BUILD OK
