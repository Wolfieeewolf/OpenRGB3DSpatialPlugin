# Builds the game wrapper DLLs users copy beside their games and packs out/game-wrappers.zip:
#   READ ME FIRST.txt
#   Tested games/<game>/      exactly the files that game needs
#   Other games/<system>/     the files for games not tested yet
#   Tools/                    ambx_play.exe
# Used by GitHub Actions and locally.
# Needs CMake and Visual Studio (C++ desktop). Run from anywhere:
#   pwsh integrations/game_wrappers/build_shims.ps1
param(
    [string]$OutDir = '',
    [switch]$Dev   # dev copy that logs to %TEMP%, into out-dev; never give it to users
)

if (-not $OutDir) { $OutDir = Join-Path $PSScriptRoot $(if ($Dev) { 'out-dev' } else { 'out' }) }

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

# folder, system, architectures, files to ship (from bin/Release)
$builds = @(
    @{ Src = 'razer/chroma_shim';               Sys = 'razer';    Arch = @('x64', 'Win32'); Ship = @('*.dll') }
    @{ Src = 'logitech/led_shim';               Sys = 'logitech'; Arch = @('x64', 'Win32'); Ship = @('*.dll') }
    @{ Src = 'lightfx/lightfx_shim';            Sys = 'lightfx';  Arch = @('x64', 'Win32'); Ship = @('*.dll') }
    @{ Src = 'icue/cg_shim';                    Sys = 'icue';     Arch = @('x64');          Ship = @('*.dll') }
    @{ Src = 'ambx/ambx_com';                   Sys = 'ambx';     Arch = @('x64', 'Win32'); Ship = @('winmm.dll') }
    @{ Src = 'ambx/kits';                       Sys = 'ambx/kits'; Arch = @('Win32');       Ship = @('*.dll', '*.fx') }
    @{ Src = 'ambx/player';                     Sys = 'ambx';     Arch = @('Win32');        Ship = @('ambx_play.exe') }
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
        cmake -S $src -B $bld -A $arch "-DGW_DEV_LOG=$(if ($Dev) { 'ON' } else { 'OFF' })" | Out-Host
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

$bin = $dist   # built files: $bin/<system>/<x86|x64>/
$pkg = Join-Path $OutDir 'pkg'
if (Test-Path $pkg) { Remove-Item $pkg -Recurse -Force }

function Add-Files([string]$Folder, [string[]]$Files) {
    $d = New-Item -ItemType Directory -Force (Join-Path $pkg $Folder)
    foreach ($f in $Files) {
        $from, $as = $f -split '=>'
        $src = Join-Path $bin $from.Trim()
        if (-not (Test-Path $src)) { throw "missing $from for $Folder" }
        $name = if ($as) { $as.Trim() } else { Split-Path $src -Leaf }
        Copy-Item $src (Join-Path $d $name) -Recurse
    }
}

# Tested games: one folder each, holding exactly what goes into that game's folder.
# Keep in step with SUPPORTED_GAMES.md and packaging/READ ME FIRST - Game wrappers.txt.
$tested = [ordered]@{
    "Brothers in Arms Hell's Highway"      = @('ambx/x86/winmm.dll')
    'TOCA Race Driver 3'                   = @('ambx/x86/winmm.dll')
    'Far Cry 2'                            = @('ambx/x86/winmm.dll')
    'Overlord (patch 1.4)'                 = @('ambx/x86/winmm.dll')
    'Supreme Commander (patch 1.1.3280)'   = @('ambx/x86/winmm.dll')
    'DEFCON (amBX build)'                  = @('ambx/x86/winmm.dll')
    'Operation Flashpoint Dragon Rising'   = @('ambx/x86/winmm.dll')
    'Tom Clancys HAWX'                     = @('ambx/x86/winmm.dll')
    'Medal of Honor Airborne'              = @('ambx/x86/winmm.dll')
    'amBX Defender'                        = @('ambx/x86/winmm.dll')
    'amOEBA'                               = @('ambx/x86/winmm.dll')
    'amBX Illuminate'                      = @('ambx/x86/winmm.dll')
    'Metamorphabet (our amBX mod)'         = @('ambx/metamorphabet/x86/dinput8.dll')
    'DOOM (2016)'                          = @('razer/x64/RzChromaSDK64.dll')
    'DubWars'                              = @('razer/x64/RzChromaSDK64.dll')
    'Cat Quest'                            = @('razer/x86/RzChromaSDK.dll')
    'Cat Quest II'                         = @('razer/x86/RzChromaSDK.dll')
    'Terraria'                             = @('logitech/x86/LogitechLed.dll', 'logitech/x86/LogitechLed.dll => LogitechLedEnginesWrapper.dll')
    'Race the Sun'                         = @('lightfx/x86/LightFX.dll')
    'Chernobylite'                         = @('icue/x64/CgSDK.x64_2017.dll')
}
foreach ($g in $tested.Keys) { Add-Files "Tested games/$g" $tested[$g] }

# Games with a kit of their own (ambx/kits) also get an ambx_kit folder.
function Add-Kit([string]$Folder, [string]$Kit) {
    Add-Files "$Folder/ambx_kit" @("ambx/kits/x86/$Kit.dll", "ambx/kits/x86/$Kit.fx")
}
Add-Kit 'Tested games/Medal of Honor Airborne' 'moha'
$untestedKits = [ordered]@{ 'Oblivion' = 'oblivion'; "Assassin's Creed" = 'assassins_creed' }
foreach ($g in $untestedKits.Keys) {
    Add-Files "Other games/Games with their own kit/$g" @('ambx/x86/winmm.dll')
    Add-Kit "Other games/Games with their own kit/$g" $untestedKits[$g]
}

# Metamorphabet also needs its effects and the patch tool.
$meta = Join-Path $root 'ambx/mods/metamorphabet'
$metaOut = Join-Path $pkg 'Tested games/Metamorphabet (our amBX mod)'
Copy-Item (Join-Path $meta 'amBX') (Join-Path $metaOut 'amBX') -Recurse
Copy-Item (Join-Path $meta 'patch_metamorphabet.py') $metaOut

# Games not tested yet: by system, 32-bit and 64-bit.
Add-Files 'Other games/amBX (32-bit games)' @('ambx/x86/winmm.dll')
Add-Files 'Other games/No lighting of its own (64-bit games)' @('ambx/x64/winmm.dll')
Add-Files 'Other games/No lighting of its own (32-bit games)' @('ambx/x86/winmm.dll')
Add-Files 'Other games/Razer Chroma (64-bit games)' @('razer/x64/RzChromaSDK64.dll', 'razer/x64/RzChromatic64.dll')
Add-Files 'Other games/Razer Chroma (32-bit games)' @('razer/x86/RzChromaSDK.dll', 'razer/x86/RzChromatic.dll')
Add-Files 'Other games/Logitech (64-bit games)' @('logitech/x64/LogitechLed.dll', 'logitech/x64/LogitechLed.dll => LogitechLedEnginesWrapper.dll')
Add-Files 'Other games/Logitech (32-bit games)' @('logitech/x86/LogitechLed.dll', 'logitech/x86/LogitechLed.dll => LogitechLedEnginesWrapper.dll')
Add-Files 'Other games/Alienware LightFX (64-bit games)' @('lightfx/x64/LightFX.dll')
Add-Files 'Other games/Alienware LightFX (32-bit games)' @('lightfx/x86/LightFX.dll')
Add-Files 'Other games/Corsair iCUE (64-bit games)' @('icue/x64/CgSDK.x64_2015.dll', 'icue/x64/CgSDK.x64_2017.dll')

# Tools and docs.
Add-Files 'Tools' @('ambx/x86/ambx_play.exe')
Copy-Item (Join-Path $root '../../packaging/READ ME FIRST - Game wrappers.txt') (Join-Path $pkg 'READ ME FIRST.txt')
Copy-Item (Join-Path $root 'SUPPORTED_GAMES.md') $pkg
Copy-Item (Join-Path $root '../../LICENSE') $pkg
Copy-Item (Join-Path $root '../../THIRD-PARTY-NOTICES.md') $pkg

$zip = Join-Path $OutDir 'game-wrappers.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $pkg '*') -DestinationPath $zip
Write-Host "Done: $zip"
