# Puts the PC's amBX setup back to stock Philips, undoing the old OpenRGB
# registry redirect. Games then get OpenRGB lighting only from the dinput8.dll
# placed beside the game exe (see Documentation/GAME_WRAPPERS.md).
#
# Run from an admin PowerShell:
#   powershell -ExecutionPolicy Bypass -File restore_stock_ambx.ps1 -WhatIf   # preview only
#   powershell -ExecutionPolicy Bypass -File restore_stock_ambx.ps1
#
# A .reg backup of the amBX class keys is written first, so this can be undone
# by double-clicking that file. Services are left exactly as they are.

#Requires -RunAsAdministrator
[CmdletBinding(SupportsShouldProcess = $true)]
param()

$ErrorActionPreference = 'Stop'
$Clsid  = '{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}'
$PfCom  = 'C:\Program Files (x86)\amBX\System\amBX_InterfacesCOM.dll'
$Sys    = 'C:\Program Files (x86)\amBX\System'
$Aside  = Join-Path $env:LOCALAPPDATA 'OpenRGB\ambx'
$Stamp  = Get-Date -Format 'yyyyMMdd_HHmmss'
New-Item -ItemType Directory -Force $Aside | Out-Null

# --- 1. Back up the amBX class keys (both registry views) -------------------
$views = @(
    @{ Reg = "HKLM\SOFTWARE\WOW6432Node\Classes\CLSID\$Clsid"; Ps = "HKLM:\SOFTWARE\WOW6432Node\Classes\CLSID\$Clsid"; Name = '32-bit' },
    @{ Reg = "HKLM\SOFTWARE\Classes\CLSID\$Clsid";             Ps = "HKLM:\SOFTWARE\Classes\CLSID\$Clsid";             Name = '64-bit' }
)
foreach ($v in $views) {
    if (Test-Path $v.Ps) {
        $out = Join-Path $Aside "ambx_clsid_$($v.Name)_backup_$Stamp.reg"
        if ($PSCmdlet.ShouldProcess($v.Reg, "Export backup to $out")) {
            & reg.exe export $v.Reg $out /y | Out-Null
            Write-Host "Backup: $out"
        }
    }
}

# --- 2. Point amBX back at Philips' own DLL ----------------------------------
$havePhilips = Test-Path $PfCom
if (-not $havePhilips) {
    Write-Warning "Philips amBX is not installed ($PfCom missing): removing the redirect instead of restoring it."
}
foreach ($v in $views) {
    $inproc = Join-Path $v.Ps 'InprocServer32'
    if (-not (Test-Path $inproc)) { continue }
    $cur = (Get-ItemProperty -Path $inproc).'(default)'
    if ($cur -notlike '*OpenRGB*') {
        Write-Host "$($v.Name): already stock ($cur)"
    }
    elseif ($havePhilips) {
        if ($PSCmdlet.ShouldProcess($inproc, "Set path to $PfCom (was $cur)")) {
            Set-ItemProperty -Path $inproc -Name '(default)' -Value $PfCom
            Set-ItemProperty -Path $inproc -Name ThreadingModel -Value 'Apartment'
            Write-Host "$($v.Name): $cur -> $PfCom"
        }
    }
    else {
        if ($PSCmdlet.ShouldProcess($v.Ps, 'Remove OpenRGB-only class key')) {
            Remove-Item -Path $v.Ps -Recurse -Force
            Write-Host "$($v.Name): removed (pointed at $cur)"
        }
    }
    $bak = Join-Path $v.Ps 'InprocServer32_OpenRGBBackup'
    if ((Test-Path $bak) -and $PSCmdlet.ShouldProcess($bak, 'Remove OpenRGB backup key')) {
        Remove-Item -Path $bak -Recurse -Force
        Write-Host "$($v.Name): removed InprocServer32_OpenRGBBackup"
    }
}

# --- 3. Clear the old launcher environment variables ------------------------
# The dinput8.dll sets what it needs inside the game; nothing global is used.
foreach ($scope in 'User', 'Machine') {
    foreach ($name in 'OPENRGB_AMBX_COM', 'OPENRGB_GW_CAPTURE', 'OPENRGB_AMBX_BIAHH', 'OPENRGB_AMBX_HH_PLAY', 'OPENRGB_AMBX_HH_PROXY') {
        $val = [Environment]::GetEnvironmentVariable($name, $scope)
        if ($null -ne $val -and $PSCmdlet.ShouldProcess("$scope env $name=$val", 'Remove')) {
            [Environment]::SetEnvironmentVariable($name, $null, $scope)
            Write-Host "Removed $scope env $name"
        }
    }
}

# --- 4. Philips amBXLink.dll copies (only if an OpenRGB one is in place) -----
$link = Join-Path $Sys 'amBXLink.dll'
$philipsLink = @((Join-Path $Sys 'amBXLink.dll.openrgb_aside'), (Join-Path $Aside 'amBXLink.dll.philips.dll')) |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if ($philipsLink) {
    $want = (Get-FileHash $philipsLink).Hash
    foreach ($dest in @($link,
            'C:\Program Files (x86)\amBX\Games\amBX Defender\amBXLink.dll',
            'C:\Program Files (x86)\amBX\Games\amOEBA\amBXLink.dll')) {
        if (-not (Test-Path (Split-Path $dest))) { continue }
        if ((Test-Path $dest) -and (Get-FileHash $dest).Hash -eq $want) { continue }
        if ($PSCmdlet.ShouldProcess($dest, "Restore Philips amBXLink.dll from $philipsLink")) {
            Copy-Item -Force $philipsLink $dest
            Write-Host "Restored $dest"
        }
    }
}

if (-not $WhatIfPreference) {
    "STOCK $(Get-Date -Format o)" | Set-Content (Join-Path $Aside '_stock_ambx_restored.txt')
}
Write-Host ''
Write-Host 'Done. Fully quit Steam (so it picks up the cleared variables), then start games from Steam.'
Write-Host 'Do not use the old Launch_*_openrgb.cmd scripts: they set the variables again.'
