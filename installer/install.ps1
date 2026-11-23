# VoxDeck installer (per-user, no admin needed)
param([string]$TestRoot = '', [switch]$Update)
# -Update: started by VoxDeck's own UPDATE NOW (the user already said yes there): no questions, VoxDeck starts again after
$Desktop = [Environment]::GetFolderPath('Desktop'); $Programs = [Environment]::GetFolderPath('Programs')
$UninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\VoxDeck'
$dest = Join-Path $env:LOCALAPPDATA 'Programs\VoxDeck'
if ($TestRoot) {
    $Desktop = Join-Path $TestRoot 'Desktop'; $Programs = Join-Path $TestRoot 'StartMenu'
    $UninstKey = 'HKCU:\Software\VoxDeckInstallerTest\Uninstall\VoxDeck'
    $dest = Join-Path $TestRoot 'Programs\VoxDeck'
    New-Item -ItemType Directory -Force $Desktop, $Programs | Out-Null
}
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

function Ask($text, $title = 'VoxDeck Setup', $buttons = 'OK', $icon = 'Information') {
    if ($TestRoot) { Add-Content (Join-Path $TestRoot 'dialogs.txt') ($title + ' | ' + ($text -replace '\r?\n',' / ')); if ($buttons -eq 'YesNo') { return 'No' } else { return 'OK' } }
    [System.Windows.Forms.MessageBox]::Show($text, $title, $buttons, $icon)
}

try {
    if (-not $Update -and (Ask "Install VoxDeck?`n`nMixer + mic FX chain + soundboard in one app (replaces Voicemeeter / FL for live voice).`n`nInstalls to: $dest" 'VoxDeck Setup' 'OKCancel' 'Question') -ne 'OK') { exit 0 }

    # close a running copy so the exe can be replaced
    Get-Process VoxDeck -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dest*" } | ForEach-Object {
        $null = $_.CloseMainWindow(); if (-not $_.WaitForExit(10000)) { $_.Kill() }
    }

    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    # the plugin bridge helpers may be running too (a 32-bit plugin open): close them with VoxDeck
    Get-Process VoxDeckBridge32, VoxDeckBridge64 -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dest*" } | ForEach-Object { $_.Kill() }
    foreach ($f in 'VoxDeck.exe', 'VoxDeckBridge32.exe', 'VoxDeckBridge64.exe', 'onnxruntime.dll', 'onnxruntime_providers_shared.dll', 'onnxruntime-LICENSE.txt', 'onnxruntime-ThirdPartyNotices.txt', 'README-VoxDeck.txt', 'VoxDeck-Setup-Guide.html', 'VoxDeck-source.zip', 'uninstall.ps1') {
        Copy-Item (Join-Path $here $f) (Join-Path $dest $f) -Force
    }

    $version = (Get-Item (Join-Path $dest 'VoxDeck.exe')).VersionInfo.ProductVersion
    if (-not $version) { $version = '1.0.0' }

    # shortcuts
    $ws = New-Object -ComObject WScript.Shell
    $targets = @(
        (Join-Path $Desktop 'VoxDeck.lnk'),
        (Join-Path $Programs 'VoxDeck.lnk')
    )
    foreach ($lnk in $targets) {
        $s = $ws.CreateShortcut($lnk)
        $s.TargetPath = Join-Path $dest 'VoxDeck.exe'
        $s.WorkingDirectory = $dest
        $s.IconLocation = (Join-Path $dest 'VoxDeck.exe') + ',0'
        $s.Description = 'VoxDeck - mixer, mic chain and soundboard'
        $s.Save()
    }

    $g = $ws.CreateShortcut((Join-Path $Programs 'VoxDeck Setup Guide.lnk'))
    $g.TargetPath = Join-Path $dest 'VoxDeck-Setup-Guide.html'
    $g.Description = 'How to set up and route VoxDeck'
    $g.Save()

    # Apps & features entry (per-user)
    $key = $UninstKey
    New-Item -Path $key -Force | Out-Null
    $props = @{
        DisplayName = 'VoxDeck'; DisplayVersion = $version; Publisher = 'Cuppax'
        InstallLocation = $dest; DisplayIcon = (Join-Path $dest 'VoxDeck.exe')
        UninstallString = "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$(Join-Path $dest 'uninstall.ps1')`""
    }
    foreach ($k in $props.Keys) { Set-ItemProperty -Path $key -Name $k -Value $props[$k] }
    Set-ItemProperty -Path $key -Name NoModify -Value 1 -Type DWord
    Set-ItemProperty -Path $key -Name NoRepair -Value 1 -Type DWord
    Set-ItemProperty -Path $key -Name EstimatedSize -Value ([int]((Get-ChildItem $dest | Measure-Object Length -Sum).Sum / 1KB)) -Type DWord

    if ($Update) {
        # an update: VoxDeck asked for it and closed itself - just start the new one (no wizard, no dialogs)
        if ($TestRoot) { Add-Content (Join-Path $TestRoot 'dialogs.txt') "update: start $version" } else { Start-Process (Join-Path $dest 'VoxDeck.exe') -WorkingDirectory $dest }
        exit 0
    }

    # what audio devices does this PC have?
    $render = Get-ChildItem 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render' -ErrorAction SilentlyContinue |
        ForEach-Object { (Get-ItemProperty "$($_.PSPath)\Properties" -ErrorAction SilentlyContinue).'{a45c254e-df1c-4efd-8020-67d146a850e0},2' }
    $hasCable = $render -contains 'CABLE Input'
    $hasVM = [bool]($render | Where-Object { $_ -like 'VoiceMeeter*' })

    $notes = @()
    if (-not $hasCable) {
        # VB-CABLE is never bundled: the wizard's "Discord mic" page offers to fetch it from vb-audio.com (it asks first)
        $notes += 'VB-CABLE (the free virtual cable VoxDeck uses as your Discord mic) is not installed yet. The setup wizard can get it for you from vb-audio.com (it asks first), or download it yourself: https://vb-audio.com/Cable/'
    }
    # no Voicemeeter needed: the APP channels capture programs straight from Windows (standalone mode)

    $msg = "VoxDeck is installed (Desktop + Start menu shortcuts).`n`n" +
           "When it starts, the SETUP WIZARD walks you through everything: your mic (any interface), headphones, " +
           "the Discord mic, which apps get their own channel, and the look. A short guided tour follows.`n`n" +
           "You can run them again any time: Menu > Run setup again / Help > Take the tour.`n" +
           "The setup guide (Start menu: VoxDeck Setup Guide) is the reference if you want the details."
    if ($hasVM) { $msg += "`n`nVoicemeeter is installed: VoxDeck doesn't need it running. Quit it (and its Run-on-startup) so audio isn't doubled." }
    if ($notes.Count) { $msg += "`n`nHeads up:`n - " + ($notes -join "`n - ") }
    $msg += "`n`nStart VoxDeck (and the setup wizard) now?"
    if ((Ask $msg 'VoxDeck installed' 'YesNo' 'Information') -eq 'Yes') { Start-Process (Join-Path $dest 'VoxDeck.exe') -ArgumentList '--setup-wizard' }
}
catch {
    Ask ("VoxDeck setup failed:`n" + $_.Exception.Message) 'VoxDeck Setup' 'OK' 'Error' | Out-Null
    exit 1
}
