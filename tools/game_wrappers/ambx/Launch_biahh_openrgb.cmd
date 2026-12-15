@echo off
REM Brothers in Arms HH - PhysX beside exe + OpenRGB CamBXCOM local.
setlocal EnableExtensions
title OpenRGB amBX - launch BiA HH

set "BIAHH_DIR=D:\Steam\steamapps\common\Brothers in Arms Hells Highway\Binaries"
set "PHYSX_COMMON=C:\Program Files (x86)\NVIDIA Corporation\PhysX\Common"
set "PHYSX_280=C:\Program Files (x86)\NVIDIA Corporation\PhysX\Engine\v2.8.0"
set "ASIDE=%LOCALAPPDATA%\OpenRGB\ambx"

tasklist /FI "IMAGENAME eq biahh.exe" 2>nul | find /I "biahh.exe" >nul
if not errorlevel 1 (
  echo biahh.exe already running - close GPF dialogs / End Task leftovers, then retry.
  pause
  exit /b 2
)

if not exist "%BIAHH_DIR%\biahh.exe" (
  echo ERROR: game not found at
  echo   %BIAHH_DIR%\biahh.exe
  pause
  exit /b 1
)

echo Ensuring PhysX 2.8 DLLs next to biahh.exe ...
if exist "%PHYSX_COMMON%\PhysXLoader.dll" copy /y "%PHYSX_COMMON%\PhysXLoader.dll" "%BIAHH_DIR%\" >nul
if exist "%PHYSX_COMMON%\PhysXUpdateLoader.dll" copy /y "%PHYSX_COMMON%\PhysXUpdateLoader.dll" "%BIAHH_DIR%\" >nul
if exist "%PHYSX_COMMON%\PhysXDevice.dll" copy /y "%PHYSX_COMMON%\PhysXDevice.dll" "%BIAHH_DIR%\" >nul
if exist "%PHYSX_280%\PhysXCore.dll" copy /y "%PHYSX_280%\PhysXCore.dll" "%BIAHH_DIR%\" >nul
if exist "%PHYSX_280%\PhysXCooking.dll" copy /y "%PHYSX_280%\PhysXCooking.dll" "%BIAHH_DIR%\" >nul

if not exist "%BIAHH_DIR%\PhysXLoader.dll" (
  echo WARNING: PhysXLoader.dll missing - install NVIDIA PhysX System Software, then re-run.
)

if exist "%ASIDE%\amBX_InterfacesCOM.dll.openrgb_new" (
  copy /y "%ASIDE%\amBX_InterfacesCOM.dll.openrgb_new" "%ASIDE%\amBX_InterfacesCOM.dll" >nul
  fc /b "%ASIDE%\amBX_InterfacesCOM.dll.openrgb_new" "%ASIDE%\amBX_InterfacesCOM.dll" >nul 2>&1
  if errorlevel 1 (
    echo WARNING: could not install the staged amBX_InterfacesCOM.dll - the old one is still live.
    echo          Close anything using it ^(a previous biahh.exe, probe tools^) and re-run.
    pause
  )
)

REM Low (1) often skips combat PlayEvent; High (3) matches Off/Low/Medium/High.
set "AMBX_Q=%USERPROFILE%\Documents\My Games\BIA Hells Highway\SumacGame\Ambience"
if not exist "%AMBX_Q%" mkdir "%AMBX_Q%" >nul 2>&1
echo 3>"%AMBX_Q%\LastAmBXQualityValue.ini"

set "OPENRGB_AMBX_COM=local"
set "OPENRGB_GW_CAPTURE=full"
set "OPENRGB_AMBX_BIAHH=%BIAHH_DIR%\biahh.exe"
set "OPENRGB_AMBX_HH_PLAY=1"
setx OPENRGB_AMBX_COM local >nul
setx OPENRGB_GW_CAPTURE full >nul
setx OPENRGB_AMBX_HH_PLAY 1 >nul
setx OPENRGB_AMBX_BIAHH "%BIAHH_DIR%\biahh.exe" >nul

set "STEAM=D:\Steam\steam.exe"
if not exist "%STEAM%" set "STEAM=C:\Program Files (x86)\Steam\steam.exe"

echo OPENRGB_AMBX_COM=local HH_PLAY=1 (no Virtual amBX)
echo Launching Steam app 15390 ...
if exist "%STEAM%" (
  start "" "%STEAM%" -applaunch 15390
) else (
  start "" steam://rungameid/15390
)
timeout /t 4
endlocal