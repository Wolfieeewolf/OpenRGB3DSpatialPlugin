# Full OpenRGB amBX bridge install (elevated).
#   .\install_ambx_bridge.ps1
#   .\install_ambx_bridge.ps1 -Uninstall
#   .\install_ambx_bridge.ps1 -Mode local
#
# Installs CamBXCOM local/proxy, copies soft capture + watcher + FXGen hooks
# under %LOCALAPPDATA%\OpenRGB\ambx\, registers watcher at HKCU Run.

param(
    [switch]$Uninstall,
    [ValidateSet('proxy', 'local')]
    [string]$Mode = 'local',
    # Keep/copy Philips DLLs for optional proxy/forward debug. OpenRGB emit does not need this.
    [switch]$WithPhilipsProxy
)

$ErrorActionPreference = 'Stop'

function Test-IsAdmin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not (Test-IsAdmin)) {
    throw 'Elevation required. Re-run from an elevated PowerShell.'
}

$Aside = Join-Path $env:LOCALAPPDATA 'OpenRGB\ambx'
$RunKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$LegacyWatchName = 'OpenRGB_amBX_BridgeWatch'
$SessionWatchInstall = Join-Path $PSScriptRoot '..\common\install_gw_session_watch.ps1'

if ($Uninstall) {
    & (Join-Path $PSScriptRoot 'install_ambx_com.ps1') -Uninstall
    $linkInstall = Join-Path $PSScriptRoot 'install_ambx_link.ps1'
    if (Test-Path $linkInstall) {
        & $linkInstall -Uninstall
    }
    Remove-ItemProperty -Path $RunKey -Name $LegacyWatchName -ErrorAction SilentlyContinue
    if (Test-Path $SessionWatchInstall) {
        & $SessionWatchInstall -Uninstall
    }
    Get-Process ambx_bridge_watch, ambx_soft_capture, gw_session_watch -ErrorAction SilentlyContinue |
        Stop-Process -Force -ErrorAction SilentlyContinue
    Write-Host 'Bridge uninstalled (COM/link restored if backup existed; Run keys cleared).'
    exit 0
}

# 1) COM (local = GW01 emit; Philips aside is optional backup for proxy only)
& (Join-Path $PSScriptRoot 'install_ambx_com.ps1') -Mode $Mode

# 2) Zinc: restore stock Philips amBXLink beside amOEBA/Defender (FunctionFour
#    AVs without it). OpenRGB capture is CamBXCOM in-proc hooks — do not swap
#    game/TEMP fspext for our shim.
$linkInstall = Join-Path $PSScriptRoot 'install_ambx_link.ps1'
if (Test-Path $linkInstall) {
    try {
        & $linkInstall
    }
    catch {
        Write-Warning "amBXLink restore skipped: $($_.Exception.Message)"
    }
}

New-Item -ItemType Directory -Force -Path $Aside | Out-Null

function Copy-Built([string]$rel, [string]$destName) {
    $cands = @(
        (Join-Path $PSScriptRoot $rel),
        (Join-Path $PSScriptRoot ($rel -replace '\\Release\\', '\'))
    )
    $src = $cands | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $src) {
        Write-Warning "Missing build artifact: $rel (build Win32 Release first)"
        return $false
    }
    Copy-Item -Force $src (Join-Path $Aside $destName)
    Write-Host "Copied $destName"
    return $true
}

# Soft desktop/meter path — OpenRGB-only, no Philips USB / windrvr6.
Copy-Built 'ambx_soft\build32\bin\Release\ambx_soft_capture.exe' 'ambx_soft_capture.exe' | Out-Null
# Legacy ambx_bridge_watch still copied for debug; HKCU Run uses gw_session_watch.
Copy-Built 'ambx_bridge\build32\bin\Release\ambx_bridge_watch.exe' 'ambx_bridge_watch.exe' | Out-Null
Copy-Built 'ambx_link\build32\bin\Release\amBXLink.dll' 'amBXLink.dll' | Out-Null

# FXGen / Audio hooks: always stage under Aside. Program Files swap only with
# -WithPhilipsProxy (optional forward debug — OpenRGB soft/meter needs none of this).
$hookDir = Join-Path $PSScriptRoot 'ambx_hooks\build32\bin\Release'
if (Test-Path $hookDir) {
    Get-ChildItem $hookDir -Filter '*.dll' | ForEach-Object {
        Copy-Item -Force $_.FullName (Join-Path $Aside $_.Name)
        Write-Host "Hook $($_.Name) -> $Aside"
    }
    if ($WithPhilipsProxy) {
        $fxGen = 'C:\Program Files (x86)\amBX\Gaming FXGen'
        $audio = 'C:\Program Files (x86)\amBX\Audio FXGen'
        $system = 'C:\Program Files (x86)\amBX\System'
        foreach ($pair in @(
            @{ Name = 'FxMeanColor.dll'; Dir = $fxGen },
            @{ Name = 'Dx9Interceptor.dll'; Dir = $fxGen },
            @{ Name = 'Dx8Interceptor.dll'; Dir = $fxGen },
            @{ Name = 'Dx10Interceptor.dll'; Dir = $fxGen },
            @{ Name = 'OpenGLInterceptor.dll'; Dir = $fxGen },
            @{ Name = 'amBXEngineWMP.dll'; Dir = $audio },
            @{ Name = 'amBX_IPCClient.dll'; Dir = $system }
        )) {
            $ours = Join-Path $Aside $pair.Name
            $dest = Join-Path $pair.Dir $pair.Name
            if ((Test-Path $ours) -and (Test-Path $pair.Dir)) {
                $philips = Join-Path $Aside ($pair.Name + '.philips.dll')
                if ((Test-Path $dest) -and -not (Test-Path $philips)) {
                    Copy-Item -Force $dest $philips
                }
                $bak = $dest + '.openrgb.bak'
                if ((Test-Path $dest) -and -not (Test-Path $bak)) {
                    Copy-Item -Force $dest $bak
                }
                Copy-Item -Force $ours $dest
                Write-Host "Installed hook -> $dest"
                if ($pair.Name -eq 'amBXEngineWMP.dll' -and (Test-Path $philips)) {
                    Copy-Item -Force $philips (Join-Path $pair.Dir 'amBXEngineWMP.philips.dll')
                    Write-Host "Philips WMP beside hook -> $(Join-Path $pair.Dir 'amBXEngineWMP.philips.dll')"
                }
            }
        }
    }
    else {
        Write-Host 'Skipping Program Files FXGen/WMP swaps (OpenRGB soft path). Pass -WithPhilipsProxy to install forwards.'
    }
}

# Cross-vendor session supervisor (Chroma + amBX helpers / EndSession).
Remove-ItemProperty -Path $RunKey -Name $LegacyWatchName -ErrorAction SilentlyContinue
Get-Process ambx_bridge_watch -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
if (Test-Path $SessionWatchInstall) {
    try {
        & $SessionWatchInstall
    }
    catch {
        Write-Warning "gw_session_watch install skipped: $($_.Exception.Message)"
        Write-Warning 'Build integrations/game_wrappers/common/gw_session_watch then re-run, or install_gw_session_watch.ps1 alone.'
    }
}
else {
    Write-Warning "Missing $SessionWatchInstall — session supervisor not registered."
}

# SDK Test Tool loads sidecar ambxrt.dll from its own folder (not CamBXCOM).
# Program Files is often locked — mirror under %LOCALAPPDATA% with our shim.
$sdkTest = 'C:\Program Files (x86)\amBX\amBX SDK (February 2009)\Tools\amBX Test Tool'
$testMirror = Join-Path $Aside 'TestTool'
$shimCands = @(
    (Join-Path $PSScriptRoot 'ambx_shim\build32\bin\Release\ambxrt.dll'),
    (Join-Path $PSScriptRoot 'ambx_shim\build32\bin\ambxrt.dll')
)
$shim = $shimCands | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($shim -and (Test-Path $sdkTest)) {
    New-Item -ItemType Directory -Force -Path $testMirror | Out-Null
    Copy-Item -Force (Join-Path $sdkTest '*') $testMirror
    Copy-Item -Force $shim (Join-Path $testMirror 'ambxrt.dll')
    # SDK Test Tool is .NET 2.0; Windows 11 26H1+ often has no NetFx3.
    # Run on the installed .NET 4 CLR instead of the broken "install 3.5" prompt.
    $cfg = Join-Path $testMirror 'TestTool.exe.config'
    @"
<?xml version="1.0" encoding="utf-8"?>
<configuration>
  <startup useLegacyV2RuntimeActivationPolicy="true">
    <supportedRuntime version="v4.0" sku=".NETFramework,Version=v4.0"/>
  </startup>
</configuration>
"@ | Set-Content -Path $cfg -Encoding UTF8
    # Stock Test Tool only pushes colours inside Play toggle — patch so sliders
    # and compass / Everywhere checkboxes re-push while Play is checked (live scrub).
    $stockBak = Join-Path $testMirror 'TestTool.exe.stock.bak'
    if (-not (Test-Path $stockBak)) {
        Copy-Item -Force (Join-Path $testMirror 'TestTool.exe') $stockBak
    }
    $patchDir = Join-Path $PSScriptRoot '_scratch\testtool_patch'
    $patcher = Join-Path $patchDir 'PatchTestTool.exe'
    if (Test-Path $patcher) {
        $patched = Join-Path $patchDir 'TestTool.patched.exe'
        & $patcher $stockBak $patched
        if ((Test-Path $patched) -and $LASTEXITCODE -eq 0) {
            Copy-Item -Force $patched (Join-Path $testMirror 'TestTool.exe')
            Write-Host 'Test Tool patched for live colour push while Play is on'
        }
        else {
            Write-Warning 'Test Tool live patch failed — colours still apply only on Play toggle'
        }
    }
    $launcher = Join-Path $Aside 'Launch_amBX_TestTool.cmd'
    @"
@echo off
cd /d "%LOCALAPPDATA%\OpenRGB\ambx\TestTool"
if exist TestTool.exe.new (
  copy /y TestTool.exe.new TestTool.exe >nul
  del /f /q TestTool.exe.new >nul 2>nul
)
start "" TestTool.exe
"@ | Set-Content -Path $launcher -Encoding ASCII
    Write-Host "Test Tool mirror + ambxrt shim -> $testMirror"
    Write-Host "Launch: $launcher"
} elseif (-not $shim) {
    Write-Warning 'ambxrt.dll not built — Test Tool will keep using Philips runtime until shim is built.'
}

$GwAside = Join-Path $env:LOCALAPPDATA 'OpenRGB\game_wrappers'
Write-Host @"

amBX bridge installed (mode=$Mode).
  Soft:    $Aside\ambx_soft_capture.exe   (no Philips required)
  Session: $GwAside\gw_session_watch.exe  (Chroma+amBX lifecycle; HKCU Run)
  Link:    $Aside\amBXLink.dll (+ beside amOEBA/Defender when present)
  COM:     OPENRGB_AMBX_COM=$Mode
  Test:    $Aside\Launch_amBX_TestTool.cmd  (shimmed; do not use Program Files TestTool.exe)
Uninstall: .\install_ambx_bridge.ps1 -Uninstall
"@
