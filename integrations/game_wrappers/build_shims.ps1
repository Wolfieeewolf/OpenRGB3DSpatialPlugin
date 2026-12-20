# Builds the game wrapper DLLs users copy beside their games, and stages them in
# out/dist/<system>/<x86|x64>/ (plus out/game-wrappers.zip). Used by GitHub Actions and locally.
# Needs CMake and Visual Studio (C++ desktop). Run from anywhere:
#   pwsh integrations/game_wrappers/build_shims.ps1
param(
    [string]$OutDir = (Join-Path $PSScriptRoot 'out')
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

# folder, system, architectures, files to ship (from bin/Release)
$builds = @(
    @{ Src = 'razer/chroma_shim';               Sys = 'razer';    Arch = @('x64', 'Win32'); Ship = @('*.dll') }
    @{ Src = 'logitech/led_shim';               Sys = 'logitech'; Arch = @('x64', 'Win32'); Ship = @('*.dll') }
    @{ Src = 'lightfx/lightfx_shim';            Sys = 'lightfx';  Arch = @('x64', 'Win32'); Ship = @('*.dll') }
    @{ Src = 'icue/cg_shim';                    Sys = 'icue';     Arch = @('x64');          Ship = @('*.dll') }
    @{ Src = 'ambx/ambx_com';                   Sys = 'ambx';     Arch = @('Win32');        Ship = @('winmm.dll', 'amBX_InterfacesCOM.dll') }
    @{ Src = 'ambx/ambx_shim';                  Sys = 'ambx';     Arch = @('Win32');        Ship = @('ambxrt.dll', 'ambx_play.exe', 'ambx_device_client.exe') }
    @{ Src = 'ambx/ambx_link';                  Sys = 'ambx';     Arch = @('Win32');        Ship = @('amBXLink.dll') }
    @{ Src = 'ambx/mods/metamorphabet/shim';    Sys = 'ambx/metamorphabet'; Arch = @('Win32'); Ship = @('dinput8.dll') }
)

$dist = Join-Path $OutDir 'dist'
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null

foreach ($b in $builds) {
    foreach ($arch in $b.Arch) {
        $tag = if ($arch -eq 'Win32') { 'x86' } else { 'x64' }
        $src = Join-Path $root $b.Src
        $bld = Join-Path $OutDir ("build/{0}-{1}" -f ($b.Src -replace '[/\\]', '_'), $tag)
        Write-Host "== $($b.Src) ($tag)"
        cmake -S $src -B $bld -A $arch | Out-Host
        if ($LASTEXITCODE) { throw "configure failed: $($b.Src) $tag" }
        cmake --build $bld --config Release --parallel | Out-Host
        if ($LASTEXITCODE) { throw "build failed: $($b.Src) $tag" }

        $bin = Join-Path $bld 'bin/Release'
        $dest = Join-Path $dist ("{0}/{1}" -f $b.Sys, $tag)
        New-Item -ItemType Directory -Force $dest | Out-Null
        foreach ($pat in $b.Ship) {
            $found = Get-ChildItem $bin -Filter $pat -File
            if (-not $found) { throw "missing $pat from $($b.Src) $tag" }
            $found | Copy-Item -Destination $dest
        }
    }
}

# Metamorphabet mod data (fx files the shim plays) and patch tool.
$meta = Join-Path $root 'ambx/mods/metamorphabet'
Copy-Item (Join-Path $meta 'amBX') (Join-Path $dist 'ambx/metamorphabet/amBX') -Recurse
Copy-Item (Join-Path $meta 'patch_metamorphabet.py') (Join-Path $dist 'ambx/metamorphabet/')

# Data files and docs.
Copy-Item (Join-Path $root 'icue/cg_cue_maps') (Join-Path $dist 'icue/cg_cue_maps') -Recurse
Copy-Item (Join-Path $root 'gamesense/gamestate_integration_openrgb.cfg') (New-Item -ItemType Directory -Force (Join-Path $dist 'gamesense'))
Copy-Item (Join-Path $root 'SUPPORTED_GAMES.md') $dist
Copy-Item (Join-Path $root '../../LICENSE') $dist
Copy-Item (Join-Path $root '../../THIRD-PARTY-NOTICES.md') $dist

$zip = Join-Path $OutDir 'game-wrappers.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $dist '*') -DestinationPath $zip
Write-Host "Done: $zip"
