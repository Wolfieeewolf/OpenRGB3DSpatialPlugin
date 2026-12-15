# Zinc amOEBA / Defender: keep stock Philips amBXLink beside the exe.
# OpenRGB capture is CamBXCOM in-proc hooks — do not replace game/TEMP fspext.
#
#   .\install_ambx_link.ps1              # restore Philips beside games (default)
#   .\install_ambx_link.ps1 -Uninstall   # same restore
#   .\install_ambx_link.ps1 -Shim        # debug only: drop OpenRGB amBXLink beside exe
param(
    [switch]$Uninstall,
    [switch]$Shim
)

$ErrorActionPreference = 'Stop'
$Aside = Join-Path $env:LOCALAPPDATA 'OpenRGB\ambx'
$Built = @(
    (Join-Path $PSScriptRoot 'ambx_link\build32\bin\Release\amBXLink.dll'),
    (Join-Path $PSScriptRoot 'ambx_link\build32\bin\amBXLink.dll')
) | Where-Object { Test-Path $_ } | Select-Object -First 1

$PhilipsAside = Join-Path $Aside 'amBXLink.dll.philips.dll'
$SysPhilips = 'C:\Program Files (x86)\amBX\System\amBXLink.dll'

$Targets = @(
    'C:\Program Files (x86)\amBX\Games\amBX Defender\amBXLink.dll',
    'C:\Program Files (x86)\amBX\Games\amOEBA\amBXLink.dll'
)

New-Item -ItemType Directory -Force -Path $Aside | Out-Null

function Get-PhilipsLink {
    foreach ($c in @(
            $PhilipsAside,
            (Join-Path $Aside 'amBXLink.dll.philips.bak'),
            $SysPhilips
        )) {
        if ((Test-Path $c) -and ((Get-Item $c).Length -eq 57344)) { return $c }
    }
    foreach ($dest in $Targets) {
        $bak = "$dest.openrgb.bak"
        if ((Test-Path $bak) -and ((Get-Item $bak).Length -eq 57344)) { return $bak }
    }
    return $null
}

if ($Shim -and -not $Uninstall) {
    if (-not $Built) {
        throw "Build Win32 Release first: cmake -S ambx_link -B ambx_link/build32 -A Win32 && cmake --build ambx_link/build32 --config Release"
    }
    foreach ($dest in $Targets) {
        $dir = Split-Path $dest
        if (-not (Test-Path $dir)) { continue }
        $bak = "$dest.openrgb.bak"
        if ((Test-Path $dest) -and -not (Test-Path $bak)) {
            Copy-Item -Force $dest $bak
        }
        if ((Test-Path $dest) -and -not (Test-Path $PhilipsAside)) {
            $srcPhilips = if (Test-Path $bak) { $bak } else { $dest }
            Copy-Item -Force $srcPhilips $PhilipsAside
        }
        Copy-Item -Force $Built $dest
        Write-Host "DEBUG shim -> $dest"
    }
    Copy-Item -Force $Built (Join-Path $Aside 'amBXLink.dll')
    Write-Host "Staged OpenRGB amBXLink under $Aside (Zinc games should use -Uninstall / default restore)."
    exit 0
}

# Default: restore stock Philips beside Zinc games (fixes FunctionFour AV).
$philips = Get-PhilipsLink
if (-not $philips) {
    throw "No Philips amBXLink (57344 bytes) found under $Aside or System — reinstall Philips amBX."
}
if (-not (Test-Path $PhilipsAside)) {
    Copy-Item -Force $philips $PhilipsAside
}

foreach ($dest in $Targets) {
    $dir = Split-Path $dest
    if (-not (Test-Path $dir)) { continue }
    Copy-Item -Force $philips $dest
    Write-Host "Restored Philips amBXLink -> $dest"
}

# Keep our built shim only under LocalAppData for non-Zinc tooling.
if ($Built) {
    Copy-Item -Force $Built (Join-Path $Aside 'amBXLink.dll')
}

Write-Host @"

Zinc amBXLink: stock Philips beside amOEBA/Defender.
  Philips backup: $PhilipsAside
  OpenRGB path: CamBXCOM hooks (install_ambx_com / bridge) — not a game-folder DLL swap.
"@
