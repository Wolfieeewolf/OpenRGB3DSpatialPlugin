# Install OpenRGB Logitech LED proxy next to a game executable.
# Writes LogitechLed.dll and LogitechLedEnginesWrapper.dll (same binary) so both
# LoadLibrary names resolve. Backs up any existing non-OpenRGB DLLs once as *.openrgb.bak.
#   -Uninstall  restores the backups (or removes the shim when there was no original).
# Note: games with anti-cheat may reject a replaced DLL; use single-player titles.
param(
    [Parameter(Mandatory = $true)]
    [string]$GameExePath,
    [string]$ShimDllPath = "",
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$GameExePath = (Resolve-Path -LiteralPath $GameExePath).Path
$gameDir = Split-Path -Parent $GameExePath
$targets = @("LogitechLed.dll", "LogitechLedEnginesWrapper.dll")

function Get-PeArchitecture([string]$path) {
    $fs = [System.IO.File]::OpenRead($path)
    try {
        $head = New-Object byte[] 64
        if ($fs.Read($head, 0, 64) -lt 64 -or $head[0] -ne 0x4D -or $head[1] -ne 0x5A) { throw "Not a PE file: $path" }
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

function Install-One([string]$from, [string]$toPath) {
    $name = Split-Path -Leaf $toPath
    if ((Test-Path -LiteralPath $toPath) -and -not (Test-IsOpenRgbShim $toPath)) {
        $backup = "$toPath.openrgb.bak"
        if (-not (Test-Path -LiteralPath $backup)) {
            Copy-Item -LiteralPath $toPath -Destination $backup -Force
            Write-Host "Backed up existing $name -> $(Split-Path -Leaf $backup)"
        }
    }
    try {
        Copy-Item -LiteralPath $from -Destination $toPath -Force
        Write-Host "  to   $toPath"
        return $true
    } catch {
        Write-Warning "Could not write $toPath (game running?): $($_.Exception.Message)"
        return $false
    }
}

function Uninstall-One([string]$toPath) {
    $backup = "$toPath.openrgb.bak"
    try {
        if (Test-Path -LiteralPath $backup) {
            Copy-Item -LiteralPath $backup -Destination $toPath -Force
            Remove-Item -LiteralPath $backup -Force
            Write-Host "Restored $toPath"
        } elseif (Test-IsOpenRgbShim $toPath) {
            Remove-Item -LiteralPath $toPath -Force
            Write-Host "Removed shim $toPath"
        }
        return $true
    } catch {
        Write-Warning "Could not restore $toPath (game running?): $($_.Exception.Message)"
        return $false
    }
}

$arch = Get-PeArchitecture $GameExePath
Write-Host "Game : $GameExePath ($arch)"

if ($Uninstall) {
    $ok = $true
    foreach ($t in $targets) { if (-not (Uninstall-One (Join-Path $gameDir $t))) { $ok = $false } }
    if (-not $ok) { exit 1 }
    Write-Host "Done."
    exit 0
}

if (-not $ShimDllPath) {
    $binCandidates = @()
    if ($arch -eq "x86") {
        $binCandidates += @(
            (Join-Path $PSScriptRoot "led_shim\build32\bin\Release"),
            (Join-Path $PSScriptRoot "led_shim\build32\bin")
        )
    } else {
        $binCandidates += @(
            (Join-Path $PSScriptRoot "led_shim\build\bin\Release"),
            (Join-Path $PSScriptRoot "led_shim\build\bin"),
            (Join-Path $PSScriptRoot "led_shim\build\Release")
        )
    }
    foreach ($binDir in $binCandidates) {
        if (-not (Test-Path -LiteralPath $binDir)) { continue }
        foreach ($name in @("LogitechLed.dll", "led_shim.dll")) {
            $candidate = Join-Path $binDir $name
            if (Test-Path -LiteralPath $candidate) {
                $ShimDllPath = $candidate
                break
            }
        }
        if ($ShimDllPath) { break }
    }
}

if (-not $ShimDllPath -or -not (Test-Path -LiteralPath $ShimDllPath)) {
    throw "Built LogitechLed.dll not found. Build led_shim first (-A x64 or Win32 to match $arch)."
}

$shimArch = Get-PeArchitecture $ShimDllPath
if ($shimArch -ne $arch) {
    throw "Shim is $shimArch but the game is $arch. Build led_shim for $arch (Win32 -> build32)."
}

Write-Host "Shim : $ShimDllPath"
$ok = $true
foreach ($t in $targets) { if (-not (Install-One $ShimDllPath (Join-Path $gameDir $t))) { $ok = $false } }
if (-not $ok) { exit 1 }
Write-Host "Done. Capture log: %TEMP%\openrgb_gw_capture_<exe>_<pid>.log"
