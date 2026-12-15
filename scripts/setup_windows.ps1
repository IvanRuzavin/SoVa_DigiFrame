<#
.SYNOPSIS
  Installs everything needed to build and flash SoVa DigiFrame on Windows.

.DESCRIPTION
  1. Host tools with winget: Git, Python, CMake, Ninja, gperf, 7-Zip, Wget,
     SEGGER J-Link.
  2. Adds 7-Zip and J-Link to your user PATH.
  3. A west workspace in the folder that contains this repository:
     Python venv, west, Zephyr v4.5.0 and its modules, Zephyr's Python
     packages, and the Zephyr SDK's ARM toolchain.
  4. firmware/include/secrets.h from the example, if you have none yet.

  Safe to run again: every step checks first and skips what is already done.

.PARAMETER SkipTools
  Skip step 1 (the winget installs), e.g. if you installed the tools by hand.

.PARAMETER Build
  Build the dual-core firmware at the end.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\setup_windows.ps1
  powershell -ExecutionPolicy Bypass -File scripts\setup_windows.ps1 -Build
#>
param(
    [switch]$SkipTools,
    [switch]$Build
)

$ErrorActionPreference = 'Stop'

$Repo      = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Workspace = Split-Path $Repo -Parent
$RepoName  = Split-Path $Repo -Leaf
$Venv      = Join-Path $Workspace '.venv'
$Board     = 'ek_ra8d2/r7ka8d2kflcac/cm85'

function Write-Step($text) { Write-Host "`n==> $text" -ForegroundColor Cyan }
function Write-Note($text) { Write-Host "    $text" }

function Update-SessionPath {
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path', 'User')
}

function Add-UserPath($dir) {
    if (-not (Test-Path $dir)) { return }
    $user = [Environment]::GetEnvironmentVariable('Path', 'User')
    if (($user -split ';') -notcontains $dir) {
        [Environment]::SetEnvironmentVariable('Path', ($user.TrimEnd(';') + ';' + $dir), 'User')
        Write-Note "Added to your PATH: $dir"
    }
}

function Invoke-Native {
    # Runs a program and stops the script if it fails.
    & $args[0] $args[1..($args.Count - 1)]
    if ($LASTEXITCODE -ne 0) { throw "'$($args -join ' ')' failed (exit code $LASTEXITCODE)" }
}

Write-Host "SoVa DigiFrame setup" -ForegroundColor Green
Write-Note "Repository: $Repo"
Write-Note "Workspace:  $Workspace  (zephyr\, modules\, .venv\ and .west\ go here)"

# --------------------------------------------------------------- 1. tools
if (-not $SkipTools) {
    Write-Step 'Host tools (winget)'
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        throw 'winget was not found. Install "App Installer" from the Microsoft Store, then run this again.'
    }
    $isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
               ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

    # Id, command that proves it is installed
    $packages = @(
        @('Git.Git',              'git'),
        @('Python.Python.3.12',   'python'),
        @('Kitware.CMake',        'cmake'),
        @('Ninja-build.Ninja',    'ninja'),
        @('oss-winget.gperf',     'gperf'),
        @('7zip.7zip',            '7z'),
        @('JernejSimoncic.Wget',  'wget.exe'),
        @('SEGGER.J-Link',        'JLink.exe')
    )
    Update-SessionPath
    Add-UserPath 'C:\Program Files\7-Zip'
    Get-ChildItem 'C:\Program Files\SEGGER' -Directory -Filter 'JLink*' -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1 | ForEach-Object { Add-UserPath $_.FullName }
    Update-SessionPath

    foreach ($p in $packages) {
        $id, $cmd = $p
        if (Get-Command $cmd -ErrorAction SilentlyContinue) {
            Write-Note "$id is already installed"
            continue
        }
        Write-Note "Installing $id ..."
        $wingetArgs = @('install', '--source', 'winget', '-e', '--id', $id,
                        '--accept-package-agreements', '--accept-source-agreements')
        # From an admin terminal winget refuses per-user ("portable")
        # packages such as Ninja, gperf and Wget; install them for all users.
        if ($isAdmin) { $wingetArgs += @('--scope', 'machine') }
        & winget @wingetArgs
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "winget could not install $id (exit code $LASTEXITCODE). Install it by hand if a later step needs it."
        }
    }

    # The two installers that do not add themselves to PATH.
    Add-UserPath 'C:\Program Files\7-Zip'
    Get-ChildItem 'C:\Program Files\SEGGER' -Directory -Filter 'JLink*' -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1 | ForEach-Object { Add-UserPath $_.FullName }
    Update-SessionPath

    foreach ($p in $packages) {
        if (-not (Get-Command $p[1] -ErrorAction SilentlyContinue)) {
            Write-Warning "$($p[1]) is still not found. Open a new terminal (PATH changes), or install $($p[0]) by hand."
        }
    }
}

# ----------------------------------------------------------- 2. workspace
Write-Step "Python virtual environment ($Venv)"
Update-SessionPath
if (-not (Test-Path (Join-Path $Venv 'Scripts\python.exe'))) {
    $py = Get-Command python -ErrorAction SilentlyContinue
    if (-not $py) { throw 'Python was not found. Open a new terminal (PATH) or install Python 3.10+.' }
    Invoke-Native python -m venv $Venv
} else {
    Write-Note 'Already there'
}
$env:Path    = (Join-Path $Venv 'Scripts') + ';' + $env:Path
$env:VIRTUAL_ENV = $Venv
Invoke-Native python -m pip install --quiet --upgrade pip
Invoke-Native python -m pip install --quiet west

Write-Step 'West workspace and Zephyr v4.5.0'
Push-Location $Workspace
try {
    if (-not (Test-Path (Join-Path $Workspace '.west'))) {
        Invoke-Native west init -l $RepoName
    } else {
        Write-Note 'Workspace already initialised'
    }
    Write-Note 'west update (the first run downloads Zephyr and the Renesas HAL, a few minutes) ...'
    Invoke-Native west update

    Write-Step "Zephyr's Python packages"
    # Before `west zephyr-export`, which needs some of them.
    Invoke-Native python -m pip install --quiet -r (Join-Path $Workspace 'zephyr\scripts\requirements.txt')
    Invoke-Native west zephyr-export

    Write-Step 'Zephyr SDK (ARM toolchain only)'
    $sdk = Get-ChildItem $HOME -Directory -Filter 'zephyr-sdk-*' -ErrorAction SilentlyContinue |
           Where-Object { Test-Path (Join-Path $_.FullName 'gnu\arm-zephyr-eabi\bin\arm-zephyr-eabi-gcc.exe') } |
           Select-Object -First 1
    if ($sdk) {
        Write-Note "Already installed: $($sdk.FullName)"
    } else {
        Push-Location (Join-Path $Workspace 'zephyr')
        try { Invoke-Native west sdk install -t arm-zephyr-eabi } finally { Pop-Location }
    }
} finally {
    Pop-Location
}

# ------------------------------------------------------------- 3. secrets
Write-Step 'Credentials (firmware\include\secrets.h)'
$secrets = Join-Path $Repo 'firmware\include\secrets.h'
if (Test-Path $secrets) {
    Write-Note 'Already there; not touched'
} else {
    Copy-Item (Join-Path $Repo 'firmware\include\secrets.example.h') $secrets
    Write-Warning "Created $secrets from the example. Put your Wi-Fi, Telegram and Firebase values in it before flashing."
}

# --------------------------------------------------------------- 4. build
if ($Build) {
    Write-Step 'Building the dual-core firmware'
    Push-Location $Workspace
    try {
        Invoke-Native west build --sysbuild -p auto -d build -b $Board (Join-Path $RepoName 'firmware')
    } finally {
        Pop-Location
    }
}

Write-Host "`nDone." -ForegroundColor Green
Write-Host @"

Every new terminal:
    cd $Workspace
    .\.venv\Scripts\Activate.ps1

Build and flash (dual core: display on the M85, network on the M33):
    west build --sysbuild -d build -b $Board $RepoName\firmware
    west flash -d build

Single core instead (everything on the M85):
    west build -d build-single -b $Board $RepoName\firmware
    west flash -d build-single

Serial log: the "JLink CDC UART Port" in Device Manager, 115200 baud.
"@
