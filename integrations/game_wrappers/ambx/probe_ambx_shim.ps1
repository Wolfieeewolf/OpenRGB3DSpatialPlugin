# Smoke-test our Win32 ambxrt.dll via SysWOW64 PowerShell (LoadLibrary + createLight/setCol/update).
param(
    [string]$ShimDllPath = ""
)

$ErrorActionPreference = "Stop"
if (-not $ShimDllPath) {
    $cands = @(
        (Join-Path $PSScriptRoot "ambx_shim\build32\bin\Release\ambxrt.dll"),
        (Join-Path $PSScriptRoot "ambx_shim\build32\bin\ambxrt.dll")
    )
    foreach ($c in $cands) {
        if (Test-Path $c) { $ShimDllPath = (Resolve-Path $c).Path; break }
    }
}
if (-not $ShimDllPath -or -not (Test-Path $ShimDllPath)) {
    throw "Build ambxrt.dll (Win32) first."
}

$ps32 = "$env:WINDIR\SysWOW64\WindowsPowerShell\v1.0\powershell.exe"
if (-not (Test-Path $ps32)) { throw "Need SysWOW64 PowerShell for x86 LoadLibrary." }

$tmp = Join-Path $env:TEMP "openrgb_ambx_smoke.ps1"
@(
    "`$dll = '$ShimDllPath'"
    'Add-Type -TypeDefinition @"'
    'using System;'
    'using System.Runtime.InteropServices;'
    'public static class AmbxSmoke {'
    '  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Ansi)] public static extern IntPtr LoadLibrary(string p);'
    '  [DllImport("kernel32", SetLastError=true, CharSet=CharSet.Ansi)] public static extern IntPtr GetProcAddress(IntPtr h, string n);'
    '  [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate int CreateIface(out IntPtr eng, uint maj, uint min, string app, string ver, IntPtr mem, byte threads);'
    '  [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate int CreateLight(IntPtr self, uint loc, uint height, out IntPtr light);'
    '  [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate int SetCol(IntPtr self, float r, float g, float b);'
    '  [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate int Update(IntPtr self, int waitMs);'
    '  [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate int Release(IntPtr self);'
    '  public static IntPtr Slot(IntPtr o, int i) { return Marshal.ReadIntPtr(o, i * IntPtr.Size); }'
    '}'
    '"@'
    '$h = [AmbxSmoke]::LoadLibrary($dll)'
    'if ($h -eq [IntPtr]::Zero) { throw "LoadLibrary failed $($([Runtime.InteropServices.Marshal]::GetLastWin32Error()))" }'
    '$create = [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer([AmbxSmoke]::GetProcAddress($h, "amBXCreateInterface"), [AmbxSmoke+CreateIface])'
    '$eng = [IntPtr]::Zero'
    '$rc = $create.Invoke([ref]$eng, 1, 0, "OpenRGBSmoke", "1.0", [IntPtr]::Zero, 0)'
    'if ($rc -ne 0 -or $eng -eq [IntPtr]::Zero) { throw "amBXCreateInterface rc=$rc" }'
    '$createLight = [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer([AmbxSmoke]::Slot($eng, 1), [AmbxSmoke+CreateLight])'
    '$update = [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer([AmbxSmoke]::Slot($eng, 7), [AmbxSmoke+Update])'
    '$release = [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer([AmbxSmoke]::Slot($eng, 0), [AmbxSmoke+Release])'
    '# loc N=1; heights TOP=2 MIDDLE=4 BOTTOM=8 — expect 9x3 cube grid'
    '$specs = @(@(1,2,1.0,0.0,0.0,"top-red"), @(1,4,0.0,1.0,0.0,"mid-green"), @(1,8,0.0,0.0,1.0,"bot-blue"))'
    'foreach ($s in $specs) {'
    '  $light = [IntPtr]::Zero'
    '  $rc = $createLight.Invoke($eng, [uint32]$s[0], [uint32]$s[1], [ref]$light)'
    '  if ($rc -ne 0) { throw "createLight $($s[5]) rc=$rc" }'
    '  $setCol = [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer([AmbxSmoke]::Slot($light, 1), [AmbxSmoke+SetCol])'
    '  [void]$setCol.Invoke($light, [float]$s[2], [float]$s[3], [float]$s[4])'
    '}'
    '[void]$update.Invoke($eng, 0)'
    'Write-Host "OK N@Top/Mid/Bot RGB cube; log under %TEMP%\openrgb_gw_capture_* (expect 9x3 grid)"'
    '[void]$release.Invoke($eng)'
) | Set-Content -Path $tmp -Encoding UTF8

& $ps32 -NoProfile -ExecutionPolicy Bypass -File $tmp
