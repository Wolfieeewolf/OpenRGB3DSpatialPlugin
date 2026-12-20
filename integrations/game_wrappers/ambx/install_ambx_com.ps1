# Install / uninstall OpenRGB CamBXCOM replacement (32-bit InprocServer32).
# Requires elevation. Never overwrites Program Files — copies Philips DLL aside.
#
#   .\install_ambx_com.ps1
#   .\install_ambx_com.ps1 -Uninstall
#   .\install_ambx_com.ps1 -Mode local

param(
    [switch]$Uninstall,
    [ValidateSet('proxy', 'local')]
    # local = emit GW01 to OpenRGB (Test Tool / games). proxy = log + forward Philips.
    [string]$Mode = 'local'
)

$ErrorActionPreference = 'Stop'
$Clsid = '{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}'
# 32-bit view of HKLM\Software\Classes on 64-bit Windows
$RegPath = "HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\$Clsid\InprocServer32"
$BackupPath = "HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\$Clsid\InprocServer32_OpenRGBBackup"
$PhilipsSrc = 'C:\Program Files (x86)\amBX\System\amBX_InterfacesCOM.dll'
$AsideDir = Join-Path $env:LOCALAPPDATA 'OpenRGB\ambx'
$AsideDll = Join-Path $AsideDir 'amBX_InterfacesCOM.philips.dll'

function Test-IsAdmin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not (Test-IsAdmin)) {
    throw 'Elevation required. Re-run from an elevated PowerShell.'
}

$candidates = @(
    (Join-Path $PSScriptRoot 'ambx_com\build32\bin\Release\amBX_InterfacesCOM.dll'),
    (Join-Path $PSScriptRoot 'ambx_com\build32\bin\amBX_InterfacesCOM.dll')
)
$OurDll = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $OurDll -and -not $Uninstall) {
    throw @"
amBX_InterfacesCOM.dll not found. Build Win32 first:
  cmake -S integrations/game_wrappers/ambx/ambx_com -B integrations/game_wrappers/ambx/ambx_com/build32 -A Win32
  cmake --build integrations/game_wrappers/ambx/ambx_com/build32 --config Release
"@
}

if ($Uninstall) {
    if (Test-Path $BackupPath) {
        $prev = (Get-ItemProperty $BackupPath).'(default)'
        if (-not (Test-Path $RegPath)) {
            New-Item -Path $RegPath -Force | Out-Null
        }
        Set-ItemProperty -Path $RegPath -Name '(default)' -Value $prev
        if ((Get-ItemProperty $BackupPath -Name ThreadingModel -ErrorAction SilentlyContinue)) {
            Set-ItemProperty -Path $RegPath -Name ThreadingModel -Value (Get-ItemProperty $BackupPath).ThreadingModel
        }
        Remove-Item $BackupPath -Recurse -Force
        Write-Host "Restored InprocServer32 -> $prev"
    }
    else {
        Write-Host 'No OpenRGB backup key found; leaving registry unchanged.'
    }
    exit 0
}

if (-not (Test-Path $PhilipsSrc)) {
    Write-Warning "Philips DLL not at $PhilipsSrc — proxy mode will fail until it is copied to $AsideDll"
}
else {
    New-Item -ItemType Directory -Force -Path $AsideDir | Out-Null
    Copy-Item -Force $PhilipsSrc $AsideDll
    Write-Host "Philips DLL aside -> $AsideDll"
}

# Backup current InprocServer32 once
if (-not (Test-Path $BackupPath)) {
    if (Test-Path $RegPath) {
        New-Item -Path $BackupPath -Force | Out-Null
        $cur = Get-ItemProperty $RegPath
        Set-ItemProperty -Path $BackupPath -Name '(default)' -Value $cur.'(default)'
        if ($cur.ThreadingModel) {
            Set-ItemProperty -Path $BackupPath -Name ThreadingModel -Value $cur.ThreadingModel
        }
        Write-Host "Backed up previous InprocServer32 -> $($cur.'(default)')"
    }
}

# Durable install: copy our COM into %LOCALAPPDATA%\OpenRGB\ambx so registry
# does not die when the build tree / worktree moves (Test Tool was stuck on a
# deleted OpenRGB3DSpatialPlugin-game-wrappers path).
New-Item -ItemType Directory -Force -Path $AsideDir | Out-Null
$AsideOur = Join-Path $AsideDir 'amBX_InterfacesCOM.dll'
Copy-Item -Force $OurDll $AsideOur
$OurDll = (Resolve-Path $AsideOur).Path

if (-not (Test-Path $RegPath)) {
    New-Item -Path $RegPath -Force | Out-Null
}
Set-ItemProperty -Path $RegPath -Name '(default)' -Value $OurDll
Set-ItemProperty -Path $RegPath -Name ThreadingModel -Value 'Apartment'

# Philips leaves a REG_MULTI_SZ value also named InprocServer32 (obfuscated path).
# CoCreate prefers that junk over (Default) and keeps loading the Program Files DLL.
Remove-ItemProperty -Path $RegPath -Name 'InprocServer32' -ErrorAction SilentlyContinue

# Also fix the non-WOW6432Node Classes key if it still points at Philips x64 —
# some hosts resolve that view; keep both pointing at our Win32 COM for Test Tool.
$RegPath64View = "HKLM:\SOFTWARE\Classes\CLSID\$Clsid\InprocServer32"
if (Test-Path $RegPath64View) {
    Set-ItemProperty -Path $RegPath64View -Name '(default)' -Value $OurDll -ErrorAction SilentlyContinue
    Set-ItemProperty -Path $RegPath64View -Name ThreadingModel -Value 'Apartment' -ErrorAction SilentlyContinue
    Remove-ItemProperty -Path $RegPath64View -Name 'InprocServer32' -ErrorAction SilentlyContinue
}

# Machine-wide default mode via env (user can override per process)
[Environment]::SetEnvironmentVariable('OPENRGB_AMBX_COM', $Mode, 'Machine')
Write-Host "Installed CamBXCOM -> $OurDll (mode=$Mode)"
Write-Host 'OPENRGB_AMBX_COM is Machine env — new processes pick it up; restart Test Tool / OpenRGB.'
Write-Host 'Probe: ambx_com\build32\bin\Release\ambx_com_probe.exe'
Write-Host 'Uninstall: .\install_ambx_com.ps1 -Uninstall'
