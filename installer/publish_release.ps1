# Publishes a VoxDeck release on GitHub: every PC running VoxDeck sees it in Menu > Check for updates.
# Usage (after build.bat, with everything committed):
#   powershell -ExecutionPolicy Bypass -File installer\publish_release.ps1 -Notes "- fixed X`n- added Y"
# What it does: checks the version is the same everywhere, builds installer\out\VoxDeck-Setup.exe from the fresh
# build, pushes main, then creates the GitHub release v<version> with the setup attached (GitHub adds its SHA-256,
# which VoxDeck checks before installing).
param([string]$Notes = '', [string]$NotesFile = '', [switch]$DryRun)
# 'Continue': Windows PowerShell 5 turns any stderr line from git / gh into an error under 'Stop'; failures are
# checked with $LASTEXITCODE and thrown explicitly
$ErrorActionPreference = 'Continue'
$inst = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $inst
$gh = 'C:\Program Files\GitHub CLI\gh.exe'
if (-not (Test-Path $gh)) { $gh = 'gh' }

# 1. one version everywhere
$cm = Get-Content (Join-Path $root 'CMakeLists.txt') -Raw
$vers = [regex]::Matches($cm, '(?m)^\s+VERSION (\d+\.\d+\.\d+)\)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
if (@($vers).Count -ne 1) { throw "CMakeLists.txt has different VERSIONs: $($vers -join ', ')" }
$version = $vers
$rc = Get-Content (Join-Path $root 'Source\VoxDeckVersion.rc') -Raw
if ($rc -notmatch [regex]::Escape("`"$version\0`"")) { throw "Source\VoxDeckVersion.rc isn't $version" }
$exe = Join-Path $root 'build\VoxDeck_artefacts\Release\VoxDeck.exe'
$built = (Get-Item $exe).VersionInfo.ProductVersion
if ($built -ne $version) { throw "The build is $built, CMakeLists.txt says $version - run build.bat" }
$tag = "v$version"
Write-Host "Releasing VoxDeck $version ($tag)"

# 2. nothing uncommitted, and the tag is new
Push-Location $root
try {
    if (git status --porcelain --untracked-files=no) { throw "Commit your changes first (git status isn't clean)" }
    $null = & $gh release view $tag 2>&1
    if ($LASTEXITCODE -eq 0) { throw "$tag is already released - bump VERSION in CMakeLists.txt + VoxDeckVersion.rc" }

    # 3. the installer from this build
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $inst 'make_installer.ps1') -Exe $exe
    $setup = Join-Path $inst 'out\VoxDeck-Setup.exe'
    if (-not (Test-Path $setup)) { throw "make_installer didn't produce $setup" }
    $hash = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()
    Write-Host "VoxDeck-Setup.exe  $([math]::Round((Get-Item $setup).Length / 1MB, 1)) MB  sha256 $hash"

    if ($DryRun) { Write-Host 'Dry run: not pushing or releasing'; return }

    # 4. push the code, then the release (the tag is made on the pushed commit)
    git push origin HEAD:main 2>&1 | Out-Host
    if ($LASTEXITCODE) { throw 'git push failed' }
    $notesPath = Join-Path $env:TEMP "voxdeck-notes-$version.md"
    if ($NotesFile) { Copy-Item $NotesFile $notesPath -Force }
    else { if (-not $Notes) { $Notes = (git log -1 --format=%s) }; Set-Content $notesPath $Notes -Encoding UTF8 }
    & $gh release create $tag $setup --target (git rev-parse HEAD) --title "VoxDeck $version" --notes-file $notesPath 2>&1 | Out-Host
    if ($LASTEXITCODE) { throw 'gh release create failed' }
    $assets = (& $gh release view $tag --json assets | ConvertFrom-Json).assets
    $digest = ($assets | Where-Object { $_.name -eq 'VoxDeck-Setup.exe' }).digest
    Write-Host "Published $tag. GitHub's digest: $digest"
    if ($digest -and $digest -ne "sha256:$hash") { Write-Warning "GitHub's checksum doesn't match the local file!" }
}
finally { Pop-Location }
