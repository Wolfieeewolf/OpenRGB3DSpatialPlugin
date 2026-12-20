# SPDX-License-Identifier: GPL-2.0-or-later
# Install Valve GSI cfg so CS2 POSTs to the OpenRGB GameSense bridge.
param(
    [string]$CfgDir = "",
    [string]$GameExePath = "",
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$CfgName = "gamestate_integration_openrgb.cfg"
$SrcCfg = Join-Path $ScriptDir $CfgName

function Find-Cs2CfgDir {
    $candidates = @()
    $steamRoots = @()

    foreach ($name in @("HKCU:\Software\Valve\Steam", "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam")) {
        try {
            $p = (Get-ItemProperty -Path $name -ErrorAction Stop).SteamPath
            if ($p) { $steamRoots += $p }
        } catch {}
    }
    foreach ($guess in @(
            "${env:ProgramFiles(x86)}\Steam",
            "$env:ProgramFiles\Steam",
            "D:\Steam",
            "E:\Steam",
            "F:\Steam"
        )) {
        if (Test-Path $guess) { $steamRoots += $guess }
    }

    $steamRoots = $steamRoots | Select-Object -Unique
    foreach ($root in $steamRoots) {
        $vdf = Join-Path $root "steamapps\libraryfolders.vdf"
        $libs = @((Join-Path $root "steamapps"))
        if (Test-Path $vdf) {
            Get-Content $vdf | ForEach-Object {
                if ($_ -match '"path"\s+"([^"]+)"') {
                    $libs += (Join-Path $Matches[1].Replace("\\", "\") "steamapps")
                }
            }
        }
        foreach ($lib in ($libs | Select-Object -Unique)) {
            $cfg = Join-Path $lib "common\Counter-Strike Global Offensive\game\csgo\cfg"
            if (Test-Path $cfg) { return $cfg }
        }
    }
    return $null
}

if ($CfgDir) {
    $destDir = $CfgDir
} elseif ($GameExePath) {
    $exeDir = Split-Path -Parent $GameExePath
    # cs2.exe lives under .../game/bin/win64; cfg is .../game/csgo/cfg
    $probe = Join-Path $exeDir "..\..\csgo\cfg"
    $destDir = [System.IO.Path]::GetFullPath($probe)
    if (-not (Test-Path $destDir)) {
        throw "Could not resolve cfg from GameExePath=$GameExePath (tried $destDir)"
    }
} else {
    $destDir = Find-Cs2CfgDir
    if (-not $destDir) {
        throw "CS2 cfg folder not found. Pass -CfgDir or -GameExePath."
    }
}

$dest = Join-Path $destDir $CfgName
Write-Host "CS2 cfg dir: $destDir"

if ($Uninstall) {
    if (Test-Path $dest) {
        Remove-Item -Force $dest
        Write-Host "Removed $dest"
    } else {
        Write-Host "Nothing to remove ($dest missing)"
    }
    exit 0
}

if (-not (Test-Path $SrcCfg)) {
    throw "Missing template $SrcCfg"
}
Copy-Item -Force $SrcCfg $dest
Write-Host "Installed $dest"
Write-Host ""
Write-Host "Next:"
Write-Host "  1. OpenRGB with Game wrapper capture on (in-plugin GSI listens on :32123)"
Write-Host "  2. Launch CS2 (restart if it was already running so GSI reloads)"
Write-Host "  (Prefer the effect's Install CS2 cfg button; this script is for automation.)"
