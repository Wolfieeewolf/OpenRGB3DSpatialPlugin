:: OpenRGB 3D Spatial Plugin Windows build.
:: Usage: scripts\build-windows.bat QT_VER MSVC_VER BITS   (BITS: 64, all that Qt 6 comes in)
:: Example: scripts\build-windows.bat 6.8.3 2022 64
@SET QT_VER=%1
@SET MSVC_VER=%2
@SET BITS=%3

@SET "PATH=%PATH%;C:\Qt\%QT_VER%\msvc%MSVC_VER%_64\bin"
@SET "PATH=%PATH%;C:\Qt\jom"

@call "C:\Program Files (x86)\Microsoft Visual Studio\%MSVC_VER%\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64

qmake OpenRGB3DSpatialPlugin.pro CONFIG-=debug_and_release CONFIG+=release
jom
move "release" "OpenRGB3DSpatialPlugin Windows %BITS%-bit"
