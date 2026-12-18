# Install OpenRGB CgSDK proxy. Games load CgSDK.x64_2015.dll or CgSDK.x64_2017.dll.
# Tee: backs up the original once as CgSDK_orig.x64_*.dll beside the shim.
#
#   .\install_icue_shim.ps1 -GameExePath "D:\Steam\...\Chernobylite.exe"
#   .\install_icue_shim.ps1 -DllDir "D:\Steam\...\CgSDKLibrary\Win64"
#   .\install_icue_shim.ps1 -DllDir "..." -Uninstall
param(
    [string]$GameExePath = "",
    [string]$DllDir = "",
    [string]$ShimDllPath = "",
    [ValidateSet("2015", "2017", "auto")]
    [string]$Year = "auto",
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"

function Get-PeArchitecture([string]$path) {
    $fs = [System.IO.File]::OpenRead($path)
    try {
        $head = New-Object byte[] 64
        if ($fs.Read($head, 0, 64) -lt 64 -or $head[0] -ne 0x4D -or $head[1] -ne 0x5A) {
            throw "Not a PE file: $path"
        }
        $peOffset = [BitConverter]::ToInt32($head, 0x3C)
        $fs.Position = $peOffset + 4
        $buf = New-Object byte[] 2
        [void]$fs.Read($buf, 0, 2)
        $machine = [BitConverter]::ToUInt16($buf, 0)
    } finally { $fs.Close() }
    switch ($machine) {
        0x014c { return "x86" }
        0x8664 { return "x64" }
        default { throw ("Unknown PE machine type 0x{0:X}" -f $machine) }
    }
}

function Test-IsOpenRgbShim([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { return $false }
    $bytes = [System.IO.File]::ReadAllBytes($path)
    $text = [System.Text.Encoding]::ASCII.GetString($bytes)
    return $text.Contains("OPENRGB_GW_CAPTURE")
}

function Resolve-DllDir {
    if ($DllDir) {
        return (Resolve-Path -LiteralPath $DllDir).Path
    }
    if (-not $GameExePath) {
        throw "Pass -GameExePath or -DllDir"
    }
    $exe = (Resolve-Path -LiteralPath $GameExePath).Path
    $root = Split-Path -Parent $exe
    # Chernobylite (and similar UE) keep CgSDK under Plugins\...\Win64, not next to the exe.
    $hits = @(Get-ChildItem -LiteralPath $root -Recurse -Filter "CgSDK.x64_*.dll" -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^CgSDK\.x64_20(15|17)\.dll$' -and $_.FullName -notmatch 'CgSDK_orig' } |
        Select-Object -First 5)
    if ($hits.Count -eq 0) {
        # Fall back: install beside the exe.
        return (Split-Path -Parent $exe)
    }
    if ($hits.Count -gt 1) {
        Write-Host "Multiple CgSDK locations:"
        $hits | ForEach-Object { Write-Host "  $($_.DirectoryName)" }
    }
    return $hits[0].DirectoryName
}

$dir = Resolve-DllDir
Write-Host "DLL dir: $dir"

$existing = Get-ChildItem -LiteralPath $dir -Filter "CgSDK.x64_*.dll" -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^CgSDK\.x64_20(15|17)\.dll$' }
$yearUse = $Year
if ($yearUse -eq "auto") {
    if ($existing | Where-Object { $_.Name -eq "CgSDK.x64_2017.dll" }) { $yearUse = "2017" }
    elseif ($existing | Where-Object { $_.Name -eq "CgSDK.x64_2015.dll" }) { $yearUse = "2015" }
    else { $yearUse = "2017" }
}
$dllName = "CgSDK.x64_$yearUse.dll"
$origName = "CgSDK_orig.x64_$yearUse.dll"
$toPath = Join-Path $dir $dllName
$origPath = Join-Path $dir $origName

$shimRoot = Join-Path $PSScriptRoot "cg_shim\build\bin"
if (-not $ShimDllPath) {
    $cand = @(
        (Join-Path $shimRoot "Release\$dllName"),
        (Join-Path $shimRoot $dllName),
        (Join-Path $shimRoot "Release\CgSDK.x64_$yearUse.dll")
    )
    $ShimDllPath = $cand | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Uninstall) {
    if (-not $ShimDllPath -or -not (Test-Path -LiteralPath $ShimDllPath)) {
        throw @"
Shim DLL not found for $dllName. Build first:
  cmake -S tools/game_wrappers/icue/cg_shim -B tools/game_wrappers/icue/cg_shim/build -A x64
  cmake --build tools/game_wrappers/icue/cg_shim/build --config Release
"@
    }
    $ShimDllPath = (Resolve-Path -LiteralPath $ShimDllPath).Path
    if ((Get-PeArchitecture $ShimDllPath) -ne "x64") {
        throw "CgSDK shim must be x64 (got $(Get-PeArchitecture $ShimDllPath))"
    }
}

if ($Uninstall) {
    if (Test-Path -LiteralPath $origPath) {
        Copy-Item -LiteralPath $origPath -Destination $toPath -Force
        Remove-Item -LiteralPath $origPath -Force
        Write-Host "Restored $toPath from $origName"
    } elseif ((Test-Path -LiteralPath $toPath) -and (Test-IsOpenRgbShim $toPath)) {
        Remove-Item -LiteralPath $toPath -Force
        Write-Host "Removed shim $toPath"
    } else {
        Write-Host "Nothing to uninstall at $toPath"
    }
    exit 0
}

# Tee backup: keep Corsair DLL as CgSDK_orig.* so our shim can forward.
if ((Test-Path -LiteralPath $toPath) -and -not (Test-IsOpenRgbShim $toPath)) {
    if (-not (Test-Path -LiteralPath $origPath)) {
        Copy-Item -LiteralPath $toPath -Destination $origPath -Force
        Write-Host "Tee backup -> $origName"
    }
}

Copy-Item -LiteralPath $ShimDllPath -Destination $toPath -Force
Write-Host "Installed OpenRGB CgSDK shim -> $toPath"
Write-Host "Source tag prefix: cg:<exe>  (emits GW01 SemanticCue type 4)"
