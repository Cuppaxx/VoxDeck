# VoxDeck uninstaller
param([string]$TestRoot = '')
$Desktop = [Environment]::GetFolderPath('Desktop'); $Programs = [Environment]::GetFolderPath('Programs')
$UninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\VoxDeck'
$dest = Join-Path $env:LOCALAPPDATA 'Programs\VoxDeck'
if ($TestRoot) {
    $Desktop = Join-Path $TestRoot 'Desktop'; $Programs = Join-Path $TestRoot 'StartMenu'
    $UninstKey = 'HKCU:\Software\VoxDeckInstallerTest\Uninstall\VoxDeck'
    $dest = Join-Path $TestRoot 'Programs\VoxDeck'
    New-Item -ItemType Directory -Force $Desktop, $Programs | Out-Null
}
Add-Type -AssemblyName System.Windows.Forms
$box = [System.Windows.Forms.MessageBox]
function Ask($text, $title, $buttons, $icon) {
    if ($TestRoot) { Add-Content (Join-Path $TestRoot 'dialogs.txt') ($title + ' | ' + ($text -replace '\r?\n',' / ')); if ($buttons -eq 'YesNo') { return 'No' } else { return 'OK' } }
    return [string]$box::Show($text, $title, $buttons, $icon)
}

if ((Ask "Uninstall VoxDeck?" 'VoxDeck' 'OKCancel' 'Question') -ne 'OK') { exit 0 }

Get-Process VoxDeck -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dest*" } | ForEach-Object {
    $null = $_.CloseMainWindow(); if (-not $_.WaitForExit(10000)) { $_.Kill() }
}
# the plugin bridge helpers (VoxDeckBridge32 / 64) end with VoxDeck; any left over would keep their exe locked
Get-Process VoxDeckBridge32, VoxDeckBridge64 -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dest*" } | ForEach-Object { $_.Kill() }
foreach ($b in 'VoxDeckBridge32.exe', 'VoxDeckBridge64.exe', 'onnxruntime.dll', 'onnxruntime_providers_shared.dll') { Remove-Item (Join-Path $dest $b) -Force -ErrorAction SilentlyContinue }

Remove-Item (Join-Path $Desktop 'VoxDeck.lnk') -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Programs 'VoxDeck.lnk') -ErrorAction SilentlyContinue
Remove-Item (Join-Path $Programs 'VoxDeck Setup Guide.lnk') -ErrorAction SilentlyContinue
Remove-Item $UninstKey -Recurse -ErrorAction SilentlyContinue
if (-not $TestRoot) { Remove-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name 'VoxDeck' -ErrorAction SilentlyContinue }

$settings = Join-Path $env:APPDATA 'VoxDeck'
if ($TestRoot) { $settings = Join-Path $TestRoot 'AppData\VoxDeck' }   # a test never even looks at the real settings
if ((Test-Path $settings) -and ((Ask "Also delete your VoxDeck settings (mixer, plugin settings, soundboard pads)?`n$settings" 'VoxDeck' 'YesNo' 'Question') -eq 'Yes')) {
    Remove-Item $settings -Recurse -Force -ErrorAction SilentlyContinue
}

Remove-Item $dest -Recurse -Force -ErrorAction SilentlyContinue
Ask 'VoxDeck was uninstalled.' 'VoxDeck' 'OK' 'Information' | Out-Null
