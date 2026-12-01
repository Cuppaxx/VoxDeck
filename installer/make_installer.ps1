# Builds installer\out\VoxDeck-Setup.exe from a frozen VoxDeck build using Windows' built-in IExpress.
# Usage: powershell -ExecutionPolicy Bypass -File installer\make_installer.ps1 [-Exe <path to VoxDeck exe>]
param([string]$Exe = '')
$ErrorActionPreference = 'Stop'
$inst = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $inst
if (-not $Exe) { $Exe = Join-Path $root 'dist\VoxDeck-release.exe' }
if (-not (Test-Path $Exe)) { throw "VoxDeck exe not found: $Exe" }

$stage = Join-Path $inst 'stage'
$out = Join-Path $inst 'out'
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $stage, $out | Out-Null

Copy-Item $Exe (Join-Path $stage 'VoxDeck.exe')
# the plugin bridge helpers (32-bit plugins; 64-bit sandbox) sit next to VoxDeck.exe
foreach ($b in 'VoxDeckBridge32.exe', 'VoxDeckBridge64.exe') {
    $p = Join-Path (Split-Path -Parent $Exe) $b
    if (-not (Test-Path $p)) { throw "$b not found next to $Exe" }
    Copy-Item $p (Join-Path $stage $b)
}
# ONNX Runtime (the stem separator) sits next to VoxDeck.exe too; its notices go with it
foreach ($d in 'onnxruntime.dll', 'onnxruntime_providers_shared.dll') {
    $p = Join-Path (Split-Path -Parent $Exe) $d
    if (-not (Test-Path $p)) { $p = Join-Path $root "libs\onnxruntime\lib\$d" }
    if (-not (Test-Path $p)) { throw "$d not found next to $Exe or in libs\onnxruntime\lib" }
    Copy-Item $p (Join-Path $stage $d)
}
Copy-Item (Join-Path $root 'libs\onnxruntime\ThirdPartyNotices.txt') (Join-Path $stage 'onnxruntime-ThirdPartyNotices.txt')
Copy-Item (Join-Path $root 'libs\onnxruntime\LICENSE') (Join-Path $stage 'onnxruntime-LICENSE.txt')
Copy-Item (Join-Path $inst 'install.ps1'), (Join-Path $inst 'uninstall.ps1'), (Join-Path $inst 'README-VoxDeck.txt'), (Join-Path $inst 'VoxDeck-Setup-Guide.html') $stage

# source bundle (AGPL/GPL: give recipients the source). JUCE itself is public: JUCE 8.0.4 from github.com/juce-framework/JUCE
$src = Join-Path $env:TEMP 'voxdeck-src'
Remove-Item $src -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $src | Out-Null
Copy-Item (Join-Path $root 'Source') (Join-Path $src 'Source') -Recurse
foreach ($f in 'CMakeLists.txt', 'build.bat', 'README.md', 'LICENSE') { if (Test-Path (Join-Path $root $f)) { Copy-Item (Join-Path $root $f) $src } }
New-Item -ItemType Directory -Force (Join-Path $src 'libs') | Out-Null
Copy-Item (Join-Path $root 'libs\FST') (Join-Path $src 'libs\FST') -Recurse
Copy-Item (Join-Path $root 'libs\vst2compat') (Join-Path $src 'libs\vst2compat') -Recurse
if (Test-Path (Join-Path $root 'libs\asiosdk')) { Copy-Item (Join-Path $root 'libs\asiosdk') (Join-Path $src 'libs\asiosdk') -Recurse }
if (Test-Path (Join-Path $root 'libs\rnnoise')) { Copy-Item (Join-Path $root 'libs\rnnoise') (Join-Path $src 'libs\rnnoise') -Recurse }
if (Test-Path (Join-Path $root 'libs\onnxruntime')) { Copy-Item (Join-Path $root 'libs\onnxruntime') (Join-Path $src 'libs\onnxruntime') -Recurse }
# what the build needs besides the code: icons, the easter egg, the mic starter presets, the Stream Deck plugin, docs
foreach ($d in 'Resources', 'docs', 'integrations') { if (Test-Path (Join-Path $root $d)) { Copy-Item (Join-Path $root $d) (Join-Path $src $d) -Recurse } }
Remove-Item (Join-Path $src 'docs\media') -Recurse -Force -ErrorAction SilentlyContinue   # README pictures: 7 MB the build doesn't need
@"
VoxDeck - (c) Cuppax. VoxDeck itself is free software under the GNU Affero General Public License v3 (LICENSE).
Source: https://github.com/Cuppaxx/VoxDeck

Licences of what's inside:

- JUCE 8 (Raw Material Software): AGPLv3 or the commercial JUCE 8 licence. Not bundled here:
  git clone --depth 1 --branch 8.0.4 https://github.com/juce-framework/JUCE.git libs/JUCE
- FST (Free Studio Technology, IOhannes m zmoelnig): GNU GPL v3 - libs/FST/LICENSE
- Steinberg ASIO SDK 2.3.4: dual-licensed, Steinberg ASIO licence or GNU GPL v3 - libs/asiosdk/common/LICENSE.txt.
  ASIO and VST are trademarks of Steinberg Media Technologies GmbH.
- RNNoise 0.2 (Xiph.Org / Jean-Marc Valin): BSD 3-clause - libs/rnnoise/COPYING
- ONNX Runtime 1.30.0 (Microsoft): MIT - libs/onnxruntime/LICENSE and libs/onnxruntime/ThirdPartyNotices.txt
  (onnxruntime.dll / onnxruntime_providers_shared.dll are Microsoft's signed builds from NuGet Microsoft.ML.OnnxRuntime)
- HT-Demucs stem separation model (Meta AI Research; ONNX export by StemSplitio): MIT. Not bundled: VoxDeck downloads
  it from https://huggingface.co/StemSplitio/htdemucs-onnx on first use, only after the user agrees.
- Fonts: VoxDeck uses fonts that come with Windows; none are bundled.

Because JUCE (AGPLv3) and FST (GPLv3) are used under their open-source licences, this source code is offered with
every copy of VoxDeck.
"@ | Set-Content (Join-Path $src 'LICENSES.txt') -Encoding UTF8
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
