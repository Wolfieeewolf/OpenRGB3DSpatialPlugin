# Install OpenRGB LightFX proxy next to a game executable as LightFX.dll.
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

function Install-One([string]$from, [string]$toPath) {
    $name = Split-Path -Leaf $toPath
    if (Test-Path $toPath) {
        $backup = "$toPath.openrgb.bak"
        if (-not (Test-Path $backup)) {
            Copy-Item $toPath $backup -Force
            Write-Host "Backed up existing $name -> $(Split-Path -Leaf $backup)"
        }
    }
    try {
        Copy-Item $from $toPath -Force
        Write-Host "  to   $toPath"
    } catch {
        Write-Warning "Could not write $toPath (game running?): $($_.Exception.Message)"
    }
}

$arch = Get-PeArchitecture $GameExePath

if (-not $ShimDllPath) {
    $binCandidates = @()
    if ($arch -eq "x86") {
        $binCandidates += @(
            (Join-Path $PSScriptRoot "lightfx_shim\build32\bin\Release"),
            (Join-Path $PSScriptRoot "lightfx_shim\build32\bin")
        )
    }
    $binCandidates += @(
        (Join-Path $PSScriptRoot "lightfx_shim\build\bin\Release"),
        (Join-Path $PSScriptRoot "lightfx_shim\build\bin"),
        (Join-Path $PSScriptRoot "lightfx_shim\build\Release")
    )
    foreach ($binDir in $binCandidates) {
        if (-not (Test-Path $binDir)) { continue }
        foreach ($name in @("LightFX.dll", "lightfx_shim.dll")) {
            $candidate = Join-Path $binDir $name
            if (Test-Path $candidate) {
                $ShimDllPath = $candidate
                break
            }
        }
        if ($ShimDllPath) { break }
    }
}

if (-not $ShimDllPath -or -not (Test-Path $ShimDllPath)) {
    throw "Built LightFX.dll not found. Build lightfx_shim first (-A Win32 for many older AlienFX titles)."
}

Write-Host "Game : $GameExePath ($arch)"
Write-Host "Shim : $ShimDllPath"
Install-One $ShimDllPath (Join-Path $gameDir "LightFX.dll")
# Some titles also probe LightFX2.dll / AlienFX aliases — copy same binary if present as demand.
foreach ($alias in @("LightFX2.dll")) {
    $existing = Join-Path $gameDir $alias
    if (Test-Path $existing) {
        Install-One $ShimDllPath $existing
    }
}
Write-Host "Done. Capture log: %TEMP%\openrgb_gw_capture_<exe>_<pid>.log"
