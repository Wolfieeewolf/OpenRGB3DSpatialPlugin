@echo off
REM ToCA Race Driver 3 (Steam 11500) - CamBXCOM local OpenRGB path + device spoof.
setlocal EnableExtensions
title OpenRGB amBX - launch Race Driver 3

set "RD3_DIR=D:\Steam\steamapps\common\Race Driver 3"
set "ASIDE=%LOCALAPPDATA%\OpenRGB\ambx"
set "INI=%RD3_DIR%\savedata\pchardwareconfig.ini"

tasklist /FI "IMAGENAME eq RD3.exe" 2>nul | find /I "RD3.exe" >nul
if not errorlevel 1 (
  echo RD3.exe already running - End Task leftovers, then retry.
  pause
  exit /b 2
)

if not exist "%RD3_DIR%\RD3.exe" (
  echo ERROR: not found %RD3_DIR%\RD3.exe
  pause
  exit /b 1
)

if exist "%ASIDE%\amBX_InterfacesCOM.dll.openrgb_new" (
  copy /y "%ASIDE%\amBX_InterfacesCOM.dll.openrgb_new" "%ASIDE%\amBX_InterfacesCOM.dll" >nul
)

if exist "%INI%" (
  powershell -NoProfile -Command "$p='%INI%'; $t=Get-Content -Raw $p; $t=[regex]::Replace($t,'(?m)^(FansEnabled)=.*','FansEnabled=1'); $t=[regex]::Replace($t,'(?m)^(ImpactRumblesEnabled)=.*','ImpactRumblesEnabled=1'); $t=[regex]::Replace($t,'(?m)^(RoadRumblesEnabled)=.*','RoadRumblesEnabled=1'); $t=[regex]::Replace($t,'(?m)^(Quality)=.*','Quality=1'); Set-Content -Path $p -Value $t -Encoding ASCII -NoNewline"
  echo Forced [amBX] enables in pchardwareconfig.ini
)

REM Device presence faked inside OpenRGB CamBXCOM. Virtual_amBX.exe NOT required.

set "OPENRGB_AMBX_COM=local"
set "OPENRGB_GW_CAPTURE=full"
setx OPENRGB_AMBX_COM local >nul
setx OPENRGB_GW_CAPTURE full >nul

set "STEAM=D:\Steam\steam.exe"
if not exist "%STEAM%" set "STEAM=C:\Program Files (x86)\Steam\steam.exe"

echo OPENRGB_AMBX_COM=local (COM device spoof - no Virtual amBX)
echo pchardwareconfig.ini Fans/Rumble/Quality forced on - no menu click needed.
echo Launching Steam app 11500 (ToCA Race Driver 3) ...
if exist "%STEAM%" (
  start "" "%STEAM%" -applaunch 11500
) else (
  start "" steam://rungameid/11500
)
timeout /t 4
endlocal