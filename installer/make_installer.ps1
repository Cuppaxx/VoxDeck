# Builds installer\out\VoxDeck-Setup.exe from a frozen VoxDeck build using Windows' built-in IExpress.
# Usage: powershell -ExecutionPolicy Bypass -File installer\make_installer.ps1 [-Exe <path to VoxDeck exe>]
param([string]$Exe = '')
$ErrorActionPreference = 'Stop'
$inst = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $inst
if (-not $Exe) { $Exe = Get-ChildItem (Join-Path $root 'dist') -Filter 'VoxDeck*.exe' | Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName }
if (-not (Test-Path $Exe)) { throw "VoxDeck exe not found: $Exe" }

$stage = Join-Path $inst 'stage'
$out = Join-Path $inst 'out'
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage, $out | Out-Null

Copy-Item $Exe (Join-Path $stage 'VoxDeck.exe')
Copy-Item (Join-Path $inst 'install.ps1'), (Join-Path $inst 'uninstall.ps1'), (Join-Path $inst 'README-VoxDeck.txt'), (Join-Path $inst 'VoxDeck-Setup-Guide.html') $stage

# source bundle (AGPL/GPL: give recipients the source). JUCE itself is public: JUCE 8.0.4 from github.com/juce-framework/JUCE
$src = Join-Path $env:TEMP 'voxdeck-src'
Remove-Item $src -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $src | Out-Null
Copy-Item (Join-Path $root 'Source') (Join-Path $src 'Source') -Recurse
foreach ($f in 'CMakeLists.txt', 'build.bat', 'README.md') { if (Test-Path (Join-Path $root $f)) { Copy-Item (Join-Path $root $f) $src } }
New-Item -ItemType Directory -Force (Join-Path $src 'libs') | Out-Null
Copy-Item (Join-Path $root 'libs\FST') (Join-Path $src 'libs\FST') -Recurse
Copy-Item (Join-Path $root 'libs\vst2compat') (Join-Path $src 'libs\vst2compat') -Recurse
if (Test-Path (Join-Path $root 'libs\asiosdk')) { Copy-Item (Join-Path $root 'libs\asiosdk') (Join-Path $src 'libs\asiosdk') -Recurse }
Set-Content (Join-Path $src 'libs\JUCE-GOES-HERE.txt') 'Put JUCE 8.0.4 here (git clone --depth 1 --branch 8.0.4 https://github.com/juce-framework/JUCE.git libs/JUCE). libs/FST/fst/fst.h is patched: speakers[8] and events[2] to match the VST2 SDK layout.'
Compress-Archive -Path (Join-Path $src '*') -DestinationPath (Join-Path $stage 'VoxDeck-source.zip') -Force
Remove-Item $src -Recurse -Force

$target = Join-Path $out 'VoxDeck-Setup.exe'
$files = @(Get-ChildItem $stage -File)
# --- build the self-extracting setup exe (setup.cpp + payload as RCDATA resources) ---
$build = Join-Path $inst 'obj'
New-Item -ItemType Directory -Force $build | Out-Null
[IO.File]::WriteAllText((Join-Path $build 'files.txt'), (($files | ForEach-Object Name) -join "`n"), [Text.Encoding]::ASCII)
$rc = "99 RCDATA `"" + ((Join-Path $build 'files.txt') -replace '\\','\\') + "`"`r`n"
for ($i = 0; $i -lt $files.Count; $i++) { $rc += "$(100 + $i) RCDATA `"" + ($files[$i].FullName -replace '\\','\\') + "`"`r`n" }
[IO.File]::WriteAllText((Join-Path $build 'setup.rc'), $rc, [Text.Encoding]::ASCII)

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$bat = Join-Path $build 'compile.cmd'
@"
@echo off
call "$vs\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "$build"
rc /nologo /fo setup.res setup.rc || exit /b 1
cl /nologo /O2 /MT /EHsc /DUNICODE /D_UNICODE "$inst\setup.cpp" setup.res /Fe:"$target" /link /SUBSYSTEM:WINDOWS shell32.lib user32.lib /MANIFEST:EMBED /MANIFESTUAC:"level='asInvoker' uiAccess='false'" || exit /b 1
"@ | Set-Content $bat -Encoding ASCII
Remove-Item $target -ErrorAction SilentlyContinue
cmd /c "`"$bat`"" | Where-Object { $_ -match 'error|warning' }
if (-not (Test-Path $target)) { throw "compile failed" }
Remove-Item $build -Recurse -Force
Get-Item $target | Select-Object FullName, Length
