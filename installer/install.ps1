# VoxDeck installer (per-user, no admin needed)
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
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

function Ask($text, $title = 'VoxDeck Setup', $buttons = 'OK', $icon = 'Information') {
    if ($TestRoot) { Add-Content (Join-Path $TestRoot 'dialogs.txt') ($title + ' | ' + ($text -replace '\r?\n',' / ')); if ($buttons -eq 'YesNo') { return 'No' } else { return 'OK' } }
    [System.Windows.Forms.MessageBox]::Show($text, $title, $buttons, $icon)
}

try {
    if ((Ask "Install VoxDeck?`n`nMixer + mic FX chain + soundboard in one app (replaces Voicemeeter / FL for live voice).`n`nInstalls to: $dest" 'VoxDeck Setup' 'OKCancel' 'Question') -ne 'OK') { exit 0 }

    # close a running copy so the exe can be replaced
    Get-Process VoxDeck -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$dest*" } | ForEach-Object {
        $null = $_.CloseMainWindow(); if (-not $_.WaitForExit(10000)) { $_.Kill() }
    }

    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    foreach ($f in 'VoxDeck.exe', 'README-VoxDeck.txt', 'VoxDeck-Setup-Guide.html', 'VoxDeck-source.zip', 'uninstall.ps1') {
        Copy-Item (Join-Path $here $f) (Join-Path $dest $f) -Force
    }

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
        DisplayName = 'VoxDeck'; DisplayVersion = '1.0'; Publisher = 'VoxDeck'
        InstallLocation = $dest; DisplayIcon = (Join-Path $dest 'VoxDeck.exe')
        UninstallString = "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$(Join-Path $dest 'uninstall.ps1')`""
    }
    foreach ($k in $props.Keys) { Set-ItemProperty -Path $key -Name $k -Value $props[$k] }
    Set-ItemProperty -Path $key -Name NoModify -Value 1 -Type DWord
    Set-ItemProperty -Path $key -Name NoRepair -Value 1 -Type DWord
    Set-ItemProperty -Path $key -Name EstimatedSize -Value ([int]((Get-ChildItem $dest | Measure-Object Length -Sum).Sum / 1KB)) -Type DWord

    # what audio devices does this PC have?
    $render = Get-ChildItem 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render' -ErrorAction SilentlyContinue |
        ForEach-Object { (Get-ItemProperty "$($_.PSPath)\Properties" -ErrorAction SilentlyContinue).'{a45c254e-df1c-4efd-8020-67d146a850e0},2' }
    $hasCable = $render -contains 'CABLE Input'
    $hasVM = [bool]($render | Where-Object { $_ -like 'VoiceMeeter*' })

    $notes = @()
    if (-not $hasCable) {
        $notes += 'VB-CABLE is NOT installed. VoxDeck uses it as your Discord mic (B1).'
        if ((Ask "VoxDeck needs the free VB-CABLE driver for its Discord mic (B1), and it isn't installed on this PC.`n`nOpen the official VB-Audio download page now? (Install it, then restart the PC.)" 'VoxDeck Setup' 'YesNo' 'Warning') -eq 'Yes') {
            Start-Process 'https://vb-audio.com/Cable/'
        }
    }
    if (-not $hasVM) { $notes += 'Voicemeeter devices not found: the DESKTOP / DISCORD / SPOTIFY channels will use fallback devices (pick them in VoxDeck).' }

    $msg = "VoxDeck is installed (Desktop + Start menu shortcuts).`n`n" +
           "Quick setup:`n" +
           " 1. Quit Voicemeeter (its VAIO devices keep working for VoxDeck's 3 channels).`n" +
           " 2. In VoxDeck, click the MIC strip's device name and pick your microphone.`n" +
           " 3. In Discord set Input Device = CABLE Output.`n" +
           " 4. Games / Chrome mic = Microphone (Steam Streaming Microphone), if you have Steam.`n" +
           " 5. IMPORT FL PROJECT if you have an FL mic preset.`n`n" +
           "The full setup + routing guide opens in your browser now (Start menu: VoxDeck Setup Guide)."
    if ($notes.Count) { $msg += "`n`nHeads up:`n - " + ($notes -join "`n - ") }
    if (-not $TestRoot) { Start-Process (Join-Path $dest 'VoxDeck-Setup-Guide.html') } else { Add-Content (Join-Path $TestRoot 'dialogs.txt') 'OPEN GUIDE' }
    $msg += "`n`nStart VoxDeck now?"
    if ((Ask $msg 'VoxDeck installed' 'YesNo' 'Information') -eq 'Yes') { Start-Process (Join-Path $dest 'VoxDeck.exe') }
}
catch {
    Ask ("VoxDeck setup failed:`n" + $_.Exception.Message) 'VoxDeck Setup' 'OK' 'Error' | Out-Null
    exit 1
}
