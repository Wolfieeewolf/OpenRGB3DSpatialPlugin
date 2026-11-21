# Install OpenRGB amBX proxy (ambxrt.dll) next to a game executable.
param(
    [Parameter(Mandatory = $true)]
    [string]$GameExePath,
    [string]$ShimDllPath = ""
)

$ErrorActionPreference = "Stop"
$GameExePath = (Resolve-Path $GameExePath).Path
$gameDir = Split-Path -Parent $GameExePath

function Get-PeArchitecture([string]$path) {
    $bytes = [byte[]](Get-Content -Path $path -Encoding Byte -TotalCount 256)
    if ($bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) { throw "Not a PE file: $path" }
    $peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
    $fs = [System.IO.File]::OpenRead($path)
    try {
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

$arch = Get-PeArchitecture $GameExePath
if ($arch -ne "x86") {
    Write-Warning "amBX runtime is Win32-only; game is $arch. Shim may not load."
}

if (-not $ShimDllPath) {
    $binCandidates = @(
        (Join-Path $PSScriptRoot "ambx_shim\build32\bin\Release"),
        (Join-Path $PSScriptRoot "ambx_shim\build32\bin"),
        (Join-Path $PSScriptRoot "ambx_shim\build\bin\Release"),
        (Join-Path $PSScriptRoot "ambx_shim\build\bin")
    )
    foreach ($binDir in $binCandidates) {
        $candidate = Join-Path $binDir "ambxrt.dll"
        if (Test-Path $candidate) {
            $ShimDllPath = $candidate
            break
        }
    }
}

if (-not $ShimDllPath -or -not (Test-Path $ShimDllPath)) {
    throw "ambxrt.dll not found. Build Win32 first:`n  cmake -S tools/game_wrappers/ambx/ambx_shim -B tools/game_wrappers/ambx/ambx_shim/build32 -A Win32`n  cmake --build tools/game_wrappers/ambx/ambx_shim/build32 --config Release"
}

$ShimDllPath = (Resolve-Path $ShimDllPath).Path
$dest = Join-Path $gameDir "ambxrt.dll"
Write-Host "Shim: $ShimDllPath"
Write-Host "Game: $GameExePath ($arch)"

if (Test-Path $dest) {
    $backup = "$dest.openrgb.bak"
    if (-not (Test-Path $backup)) {
        Copy-Item $dest $backup -Force
        Write-Host "Backed up existing ambxrt.dll -> ambxrt.dll.openrgb.bak"
    }
}

Copy-Item $ShimDllPath $dest -Force
Write-Host "Installed ambxrt.dll -> $dest"
Write-Host "Launch the game with Game wrapper capture running; log: %TEMP%\openrgb_gw_capture_latest.log"
