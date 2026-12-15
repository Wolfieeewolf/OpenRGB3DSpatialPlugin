# Smoke checks for amBX full-parity path (no Philips USB required).
# Run after building Win32 Release artifacts for shim/com/soft/bridge/hooks.
#
#   .\smoke_ambx_parity.ps1
#   .\smoke_ambx_parity.ps1 -Seconds 2

param(
    [double]$Seconds = 2
)

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$failed = 0

function Ok([string]$msg) { Write-Host "OK  $msg" -ForegroundColor Green }
function Fail([string]$msg) { Write-Host "FAIL $msg" -ForegroundColor Red; $script:failed++ }

$play = Join-Path $Root 'ambx_shim\build32\bin\Release\ambx_play.exe'
if (-not (Test-Path $play)) {
    Fail "missing ambx_play.exe — build ambx_shim Win32 Release"
} else {
    $bn = 'C:\Program Files (x86)\amBX\amBX SDK (February 2009)\amBX_Effects_Library\Alerts_Rewards\alert_blue.amBX_bn'
    if (Test-Path $bn) {
        & $play --udp --seconds $Seconds --quiet $bn
        if ($LASTEXITCODE -eq 0) { Ok "ambx_play .amBX_bn → GW01 ($bn)" }
        else { Fail "ambx_play bn exit $LASTEXITCODE" }
    } else {
        Write-Host "SKIP bn library not installed at SDK path"
    }

    $rumbleBn = 'C:\Program Files (x86)\amBX\amBX SDK (February 2009)\amBX_Effects_Library\amBX_Elements\rumble\rumble_hit.amBX_bn'
    if (Test-Path $rumbleBn) {
        $env:OPENRGB_GW_CAPTURE = 'full'
        $before = Get-ChildItem $env:TEMP -Filter 'openrgb_gw_capture_*.log' -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
        & $play --udp --seconds $Seconds --quiet $rumbleBn
        if ($LASTEXITCODE -ne 0) {
            Fail "ambx_play rumble_hit exit $LASTEXITCODE"
        } else {
            Start-Sleep -Milliseconds 200
            $log = Get-ChildItem $env:TEMP -Filter 'openrgb_gw_capture_*.log' -ErrorAction SilentlyContinue |
                Sort-Object LastWriteTime -Descending | Select-Object -First 1
            if (-not $log) {
                Fail "no capture log after rumble_hit"
            } else {
                $tail = Get-Content $log.FullName -Tail 80 -ErrorAction SilentlyContinue
                $aux = $tail | Where-Object { $_ -match 'amBX\.aux' }
                $wave = $tail | Where-Object { $_ -match 'wave=.*(hit|amBX_hit|thud|explosion)' }
                if ($aux) { Ok "AmbxAux emit in capture log" }
                else { Fail "no amBX.aux lines after rumble_hit ($($log.Name))" }
                if ($wave) { Ok "waveform name in aux log" }
                else { Write-Host "WARN rumble_hit: no wave= name in last 80 lines (may be lights-only markup)" -ForegroundColor Yellow }
            }
        }
        if ($before) { } # keep env for rest of smoke
    }

    $sdkEx = 'C:\Program Files (x86)\amBX\amBX SDK (February 2009)\amBX_Examples'
    if (Test-Path $sdkEx) {
        $sample = Get-ChildItem -Path $sdkEx -Recurse -Include *.amBX,*.ambx -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($sample) {
            & $play --udp --seconds $Seconds --quiet $sample.FullName
            if ($LASTEXITCODE -eq 0) { Ok "ambx_play SDK example $($sample.Name)" }
            else { Fail "ambx_play example exit $LASTEXITCODE" }
        }
    }
}

$soft = Join-Path $Root 'ambx_soft\build32\bin\Release\ambx_soft_capture.exe'
if (Test-Path $soft) {
    & $soft --desktop --fps 8 --seconds $Seconds
    if ($LASTEXITCODE -eq 0) { Ok "ambx_soft_capture --desktop" }
    else { Fail "soft capture exit $LASTEXITCODE" }
} else {
    Fail "missing ambx_soft_capture.exe"
}

$watch = Join-Path $Root 'ambx_bridge\build32\bin\Release\ambx_bridge_watch.exe'
if (Test-Path $watch) { Ok "ambx_bridge_watch.exe present" }
else { Fail "missing ambx_bridge_watch.exe" }

$com = Join-Path $Root 'ambx_com\build32\bin\Release\amBX_InterfacesCOM.dll'
$probe = Join-Path $Root 'ambx_com\build32\bin\Release\ambx_com_probe.exe'
if ((Test-Path $com) -and (Test-Path $probe)) {
    & $probe --local $com
    if ($LASTEXITCODE -eq 0) { Ok "ambx_com_probe --local" }
    else { Fail "com probe exit $LASTEXITCODE" }
} else {
    Fail "missing ambx_com build"
}

$hooks = Join-Path $Root 'ambx_hooks\build32\bin\Release'
if (Test-Path $hooks) {
    foreach ($n in @('FxMeanColor.dll','Dx9Interceptor.dll','amBXEngineWMP.dll','amBX_IPCClient.dll')) {
        if (Test-Path (Join-Path $hooks $n)) { Ok "hook $n" }
        else { Fail "missing hook $n" }
    }
} else {
    Write-Host "SKIP ambx_hooks not built yet"
}

$install = Join-Path $Root 'install_ambx_bridge.ps1'
if (Test-Path $install) { Ok "install_ambx_bridge.ps1 present" }
else { Fail "missing install_ambx_bridge.ps1" }

if ($failed -gt 0) {
    Write-Host "`n$failed check(s) failed" -ForegroundColor Red
    exit 1
}
Write-Host "`nAll smoke checks passed" -ForegroundColor Green
exit 0
