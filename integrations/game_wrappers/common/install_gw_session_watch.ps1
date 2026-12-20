# Install / uninstall the cross-vendor game-wrapper session supervisor.
#   .\install_gw_session_watch.ps1
#   .\install_gw_session_watch.ps1 -Uninstall
#
# Copies gw_session_watch.exe + catalog to %LOCALAPPDATA%\OpenRGB\game_wrappers\,
# registers HKCU Run, stops legacy ambx_bridge_watch.

param(
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'

$Aside = Join-Path $env:LOCALAPPDATA 'OpenRGB\game_wrappers'
$AmbXAside = Join-Path $env:LOCALAPPDATA 'OpenRGB\ambx'
$RunKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$WatchName = 'OpenRGB_GW_SessionWatch'
$LegacyWatchName = 'OpenRGB_amBX_BridgeWatch'

function Stop-Watchers {
    Get-Process gw_session_watch, ambx_bridge_watch, ambx_soft_capture -ErrorAction SilentlyContinue |
        Stop-Process -Force -ErrorAction SilentlyContinue
}

if ($Uninstall) {
    Remove-ItemProperty -Path $RunKey -Name $WatchName -ErrorAction SilentlyContinue
    Remove-ItemProperty -Path $RunKey -Name $LegacyWatchName -ErrorAction SilentlyContinue
    Stop-Watchers
    Write-Host 'gw_session_watch uninstalled (Run keys cleared; processes stopped).'
    exit 0
}

New-Item -ItemType Directory -Force -Path $Aside | Out-Null

$exeCands = @(
    (Join-Path $PSScriptRoot 'gw_session_watch\build\bin\Release\gw_session_watch.exe'),
    (Join-Path $PSScriptRoot 'gw_session_watch\build\bin\gw_session_watch.exe'),
    (Join-Path $PSScriptRoot 'gw_session_watch\build\Release\gw_session_watch.exe'),
    (Join-Path $PSScriptRoot 'gw_session_watch\build32\bin\Release\gw_session_watch.exe'),
    (Join-Path $PSScriptRoot 'gw_session_watch\build32\bin\gw_session_watch.exe')
)
$exe = $exeCands | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $exe) {
    throw @"
gw_session_watch.exe not found. Build first:
  cmake -S integrations/game_wrappers/common/gw_session_watch -B integrations/game_wrappers/common/gw_session_watch/build -A x64
  cmake --build integrations/game_wrappers/common/gw_session_watch/build --config Release
"@
}

$destExe = Join-Path $Aside 'gw_session_watch.exe'
Stop-Watchers
Start-Sleep -Milliseconds 300
Copy-Item -Force $exe $destExe
Write-Host "Copied $destExe"

$catalogSrc = Join-Path $PSScriptRoot 'gw_session_catalog.txt'
if (Test-Path $catalogSrc) {
    Copy-Item -Force $catalogSrc (Join-Path $Aside 'gw_session_catalog.txt')
    Write-Host "Copied gw_session_catalog.txt"
}

# Prefer session watch over legacy amBX-only watcher.
Remove-ItemProperty -Path $RunKey -Name $LegacyWatchName -ErrorAction SilentlyContinue
Set-ItemProperty -Path $RunKey -Name $WatchName -Value "`"$destExe`""
Start-Process -FilePath $destExe
Write-Host "Watcher registered and started: $destExe"
Write-Host "Log: `$env:TEMP\openrgb_gw_session_watch.log"
Write-Host "Soft capture still expected under: $AmbXAside\ambx_soft_capture.exe (amBX soft helpers)"
Write-Host "Uninstall: .\install_gw_session_watch.ps1 -Uninstall"
