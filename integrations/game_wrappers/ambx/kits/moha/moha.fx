# Medal of Honor: Airborne
#
# How this game's own events and scenes feel. Edit it, save, start the game again.
# Events not listed here use the wrapper's standard effects. Listing one of those
# (hit_normal, fire_rifle, landed, player_death, ...) replaces it for this game.
#
#   event <name> [<name> ...] [until <name>]     with "until": held until that event
#     fan <0-1>
#     rumble <shape> <0-1>          shapes: hit thud explosion shot road soft hard quake
#                                   engine crash boing rattle thunder
#     light #rrggbb <0-1>
#   Any line can add: at= (starts this many milliseconds after the event)   attack= hold= release= (milliseconds)   speed=<0-1> (rumble)
#     cells=front|sides|back|left|right or nw,n,ne,w,c,e,sw,s,se        from=movement (fan: blows
#     from the way the player moves)
#
#   scene <name>                    cues against the scene's own seconds
#     <seconds> left=<0-1> right=<0-1> fan=<0-1>
#     <seconds> play=<event>        starts that event at this moment

# The EA logo video: C-47s pass low over the emblem at 8.3 and 9.4 s, a parachute sweeps
# by at 12.3, the camera flies through it at 16.
scene ea_logo
  6.75  left=0.00 right=0.00 fan=0.00
  7.50  left=0.20 right=0.16 fan=0.15
  8.25  left=0.50 right=0.42 fan=0.60
  8.80  left=0.48 right=0.55 fan=0.80
  9.25  left=0.34 right=0.45 fan=0.70
  9.50  left=0.42 right=0.55 fan=0.70
  10.0  left=0.18 right=0.22 fan=0.40
  10.6  left=0.30 right=0.30 fan=0.30
  11.8  left=0.22 right=0.22 fan=0.30
  12.25 left=0.65 right=0.65 fan=0.70
  12.8  left=0.28 right=0.28 fan=0.50
  13.6  left=0.14 right=0.14 fan=0.20
  15.0  left=0.12 right=0.12 fan=0.10
  15.5  left=0.38 right=0.38 fan=0.40
  16.1  left=0.75 right=0.75 fan=0.90
  16.5  left=0.60 right=0.60 fan=0.80
  17.2  left=0.10 right=0.10 fan=0.30
  17.6  left=0.00 right=0.00 fan=0.00

# The menu: C-47s slide in and settle one by one (bottom 3.8 s, right 5.3, left 6.4, the
# one with the logo about 7), then hang there. The hovering loop after it stays quiet.
scene menu_planes
  0.0   left=0.10 right=0.10 fan=0.20
  1.2   left=0.24 right=0.26 fan=0.50
  3.8   left=0.38 right=0.44 fan=0.60
  5.3   left=0.46 right=0.50 fan=0.70
  6.4   left=0.50 right=0.36 fan=0.70
  7.2   left=0.32 right=0.26 fan=0.45
  8.4   left=0.14 right=0.12 fan=0.20
  10.   left=0.00 right=0.00 fan=0.00

# ---- Cutscenes ----------------------------------------------------------------------
# Explosions, planes, tanks and wind that the game's own camera shakes leave out; where it
# has a shake, that is the rumble. Nothing for other people's gunfire: that is for yours.
event scene_grenade
  rumble explosion 0.85 hold=150 release=650
  fan 0.75 attack=60 hold=500 release=1200
event scene_blast
  rumble explosion 1 hold=250 release=900
  fan 0.9 attack=60 hold=700 release=1500
event scene_thud
  rumble thud 0.6 hold=120 release=300
event scene_knock
  rumble thud 0.3 hold=80 release=200

# Husky, the gate of the hamlet: a grenade, then you run for cover.
scene husky_hamlet_gate
  0.0   play=scene_grenade
  4.8   fan=0.00
  5.6   fan=0.40
  7.6   fan=0.40
  8.6   fan=0.00
# Husky, the end: two C-47s come over the town hall at 29 s, then a parachute comes down
# on the camera.
scene husky_end
  22.0  left=0.00 right=0.00 fan=0.00
  26.0  left=0.12 right=0.10 fan=0.20
  28.5  left=0.36 right=0.30 fan=0.60
  29.4  left=0.46 right=0.42 fan=0.85
  30.1  left=0.34 right=0.44 fan=0.80
  32.0  left=0.10 right=0.14 fan=0.45
  33.5  left=0.00 right=0.00 fan=0.40
  34.9  left=0.00 right=0.00 fan=0.70
  36.0  left=0.00 right=0.00 fan=0.00

# Avalanche, the end: flying with the bombers, then the last bomb's fire.
scene avalanche_end
  0.0   fan=0.30
  4.7   fan=0.50
  8.8   fan=0.40
  9.2   fan=0.00
  13.0  play=scene_blast
  15.4  fan=0.00
  17.0  fan=0.35
  21.0  fan=0.35
  23.0  fan=0.00

# Neptune: the tank breaks through the wall. Two grenades clear the casemate. At the end
# C-47s pass on the right, on the left, far left, and right over you.
scene neptune_tank
  3.64  play=scene_blast
scene neptune_casemate
  0.53  play=scene_grenade
  1.27  play=scene_grenade
scene neptune_end
  13.0  left=0.00 right=0.00 fan=0.00
  14.4  left=0.06 right=0.28 fan=0.35
  15.8  left=0.10 right=0.10 fan=0.25
  17.0  left=0.28 right=0.06 fan=0.35
  18.8  left=0.00 right=0.00 fan=0.10
  21.0  left=0.00 right=0.00 fan=0.10
  22.3  left=0.14 right=0.00 fan=0.20
  24.0  left=0.06 right=0.06 fan=0.20
  26.8  left=0.46 right=0.46 fan=0.85
  29.2  left=0.10 right=0.10 fan=0.35
  31.0  left=0.00 right=0.00 fan=0.00

# Market Garden: the mound blows up and the Tiger climbs over it (it lands with the game's
# own shake), later it starts up again and rolls on. At the end tanks grind together.
scene market_tiger
  3.40  play=scene_blast
  4.8   left=0.00 right=0.00
  6.5   left=0.24 right=0.24
  9.4   left=0.38 right=0.38
  10.1  left=0.00 right=0.00
  29.4  left=0.00 right=0.00
  29.8  left=0.26 right=0.26
  31.0  left=0.14 right=0.14
  35.2  left=0.24 right=0.24
  37.2  left=0.44 right=0.44
  38.6  left=0.18 right=0.18
  40.5  left=0.00 right=0.00
scene market_end
  0.0   left=0.10 right=0.10
  2.9   left=0.24 right=0.24
  3.1   left=0.46 right=0.40
  6.4   left=0.40 right=0.46
  6.6   left=0.16 right=0.16
  7.70  play=scene_thud
  9.0   left=0.12 right=0.12
  11.0  left=0.00 right=0.00

# Varsity: a train thunders by. In the flak tower the lift starts and stops (its landing
# has the game's own shake).
scene factory_train
  0.0   left=0.10 right=0.10 fan=0.10
  1.8   left=0.36 right=0.30 fan=0.50
  3.4   left=0.32 right=0.38 fan=0.45
  4.9   left=0.16 right=0.20 fan=0.20
  6.9   left=0.00 right=0.00 fan=0.00
scene tower_lift
  0.0   play=scene_knock
  16.68 play=scene_knock

# ---- The jump -----------------------------------------------------------------------
# In the plane: a breeze through the open door and a faint hum; the bangs come from the
# game's own shakes. Shuffling to the door it picks up, and at the door it roars. The jump
# itself is wind rushing past, not shaking.
event flying_start until flying_stop
  fan 0.2 attack=1000 release=1500
  rumble road 0.12 speed=0.5 attack=1000 release=1000
event ToTheDoor_Footsteps
  fan 0.5 attack=1500 hold=2500 release=1500
event plane_door until plane_door_stop
  fan 0.85 attack=300 release=800
  rumble road 0.12 speed=0.5 attack=100 release=300
event parachute_jump_start until parachute_jump_stop
  fan 1 attack=50 release=1500
  rumble road 0.08 speed=0.2 attack=300 release=400

# ---- Firing -------------------------------------------------------------------------
# The right hand is on the trigger (and on your mouse), the butt in the right shoulder:
# that side gets the kick. The left hand holds the gun up front (and is on your WASD
# keys): it gets less, and nothing from a pistol. Strength follows the damage each gun
# does in the game, length its rate of fire, so automatic fire stays separate knocks.

event fire_mauser
  rumble hard 0.5 cells=right hold=60 release=70
  light #ffc860 0.4 hold=25 release=90 cells=front
event fire_colt45
  rumble hard 0.65 cells=right hold=80 release=100
  light #ffc860 0.5 hold=30 release=120 cells=front

event fire_mp40
  rumble hard 0.55 cells=right hold=45 release=35
  rumble hard 0.25 cells=left hold=45 release=35
  light #ffc860 0.45 hold=25 release=60 cells=front
event fire_thompson
  rumble hard 0.62 cells=right hold=40 release=25
  rumble hard 0.32 cells=left hold=40 release=25
  light #ffc860 0.5 hold=25 release=50 cells=front
event fire_stg44
  rumble hard 0.72 cells=right hold=60 release=55
  rumble hard 0.4 cells=left hold=60 release=55
  light #ffc860 0.55 hold=30 release=80 cells=front
event fire_bar
  rumble hard 0.85 cells=right hold=70 release=50
  rumble hard 0.5 cells=left hold=70 release=50
  light #ffc860 0.65 hold=30 release=90 cells=front

event fire_g43
  rumble hard 0.8 cells=right hold=90 release=140
  rumble thud 0.4 cells=left hold=80 release=120
  light #ffc860 0.65 hold=35 release=150 cells=front
event fire_garand
  rumble hard 0.87 cells=right hold=100 release=150
  rumble thud 0.45 cells=left hold=90 release=130
  light #ffc860 0.7 hold=40 release=160 cells=front
event fire_k98
  rumble hard 0.93 cells=right hold=120 release=200
  rumble thud 0.52 cells=left hold=110 release=170
  light #ffc860 0.75 hold=40 release=180 cells=front
event fire_springfield
  rumble hard 1 cells=right hold=130 release=240
  rumble thud 0.6 cells=left hold=120 release=200
  light #ffc860 0.8 hold=45 release=200 cells=front

event fire_m12_shotgun
  rumble hard 1 cells=right hold=170 release=260
  rumble hard 0.75 cells=left hold=150 release=230
  light #ffc860 0.9 hold=50 release=220 cells=front

# Rockets hardly kick: they roar past the right ear and blow out behind.
event fire_panzerschreck
  rumble explosion 1 cells=right hold=250 release=600
  rumble explosion 0.65 cells=left at=40 hold=220 release=500
  fan 0.9 cells=back hold=250 release=700
  fan 0.5 cells=front,sides hold=200 release=600
  light #ffb050 1 hold=80 release=500
event fire_m18
  rumble explosion 0.85 cells=right hold=180 release=400
  rumble thud 0.5 cells=left hold=140 release=250
  fan 0.8 cells=back hold=200 release=500
  fan 0.35 cells=front,sides hold=150 release=400
  light #ffb050 0.8 hold=60 release=350
# A rifle grenade: a dull shove.
event fire_grenade_launcher
  rumble thud 1 cells=right hold=180 release=280
  rumble thud 0.6 cells=left hold=160 release=240
  light #ffc860 0.5 hold=40 release=160 cells=front

# The mounted MG 42 is too fast to feel shot by shot: both hands on a buzz saw.
event fire_mounted_machinegun
  rumble rattle 0.9 speed=1 hold=90 release=80
  light #ffc860 0.6 hold=30 release=60 cells=front

# ---- Weapon handling ----------------------------------------------------------------
# These names are the game's own sounds in the animations of your hands, so every click
# is in time, with faster upgraded guns too. Which hand does what is measured from the
# same animations: the right hand works the Garand and the two bolt-action rifles, the
# left everything else (magazines, pumps, slides and the bolts of the automatics).

# M1 Garand. The empty clip jumps out to the right and rings.
event WpnPing_PC_Garand
  rumble hard 0.75 cells=right hold=60 release=50
  rumble rattle 0.45 speed=1 cells=right at=110 hold=60 release=420
  rumble rattle 0.2 speed=1 cells=left at=170 hold=40 release=260
  light #fff0c0 0.3 cells=ne hold=30 release=220
event WpnReload_Garand_ClipUp
  rumble soft 0.25 cells=right hold=60 release=40
event WpnReload_Garand_ClipIn
  rumble thud 0.6 cells=right hold=90 release=80
  rumble thud 0.35 cells=left hold=80 release=80
event WpnReload_Garand_BoltForward
  rumble hard 0.8 cells=right hold=70 release=90
  rumble thud 0.45 cells=left at=30 hold=60 release=90
event WpnReload_Garand_Grenade WpnUnequip_Garand_Grenade
  rumble thud 0.45 cells=right hold=100 release=100
  rumble soft 0.25 cells=left hold=90 release=80

# Bolt action: Springfield and K98. Up, back, the case flies out, forward, down.
event WpnReload_Springfield_BoltUp WpnReload_K98_BoltUp
  rumble hard 0.4 cells=right hold=50 release=30
event WpnReload_Springfield_BoltBack WpnReload_K98_BoltBack
  rumble rattle 0.55 speed=0.8 cells=right hold=90 release=40
  rumble thud 0.35 cells=left at=60 hold=60 release=70
event BulletTing
  rumble rattle 0.25 speed=1 cells=right hold=40 release=160
event WpnReload_Springfield_BoltForward WpnReload_K98_BoltForward
  rumble rattle 0.6 speed=0.8 cells=right hold=80 release=40
  rumble soft 0.25 cells=left hold=60 release=60
event WpnReload_Springfield_BoltDown WpnReload_K98_BoltDown
  rumble hard 0.75 cells=right hold=60 release=70
  rumble thud 0.4 cells=left hold=60 release=80
event WpnReload_Springfield_LoadShell WpnReload_K98_LoadShell
  rumble thud 0.4 cells=right hold=60 release=60

# Shotgun: shells go in from below, the left hand works the pump.
event WpnReload_PC_Shotgun_Shell
  rumble thud 0.45 cells=right hold=60 release=60
event WpnReload_PC_Shotgun_Pump_In
  rumble rattle 0.65 speed=0.6 cells=left hold=80 release=50
  rumble thud 0.4 cells=right hold=60 release=60
event WpnReload_PC_Shotgun_Pump_Out
  rumble hard 0.85 cells=left hold=80 release=100
  rumble thud 0.5 cells=right hold=70 release=80

# Magazine guns: Thompson, MP40, StG 44, BAR, G43.
event WpnReloadClick_PC_Thompson BAR_RELOAD_2_MAGCLICK
  rumble hard 0.3 cells=left hold=50 release=30
event WpnReloadClipOut_PC_Thompson WpnReload_MP40_ClipOut WpnReloadClipOut_PC_STG44 G43_WpnReloadClipOut_PC_STG44 BAR_RELOAD_3_MAGOUT
  rumble rattle 0.4 speed=0.6 cells=left hold=70 release=60
event WpnReloadClipIn_PC_Thompson WpnReload_MP40_ClipIn WpnReloadClipIn_PC_STG44
  rumble hard 0.65 cells=left hold=80 release=80
  rumble soft 0.3 cells=right hold=70 release=70
event BAR_RELOAD_4_MAGIN G43_BAR_RELOAD_4_MAGIN
  rumble thud 0.75 cells=left hold=100 release=100
  rumble soft 0.35 cells=right hold=80 release=80
event WpnReloadDrumOut_PC_Thompson
  rumble rattle 0.5 speed=0.4 cells=left hold=120 release=100
event WpnReloadDrumIn_PC_Thompson
  rumble thud 0.8 cells=left hold=120 release=120
  rumble soft 0.35 cells=right hold=90 release=90
event WpnReloadClipSlap_PC_Thompson
  rumble hard 0.75 cells=left hold=60 release=70
event WpnReloadBolt_PC_Thompson WpnReload_MP40_Bolt BAR_RELOAD_5_SLIDEPULL G43_WpnSwapIn_PC_Springfield
  rumble hard 0.75 cells=left hold=80 release=90
  rumble soft 0.3 cells=right hold=60 release=70
event WpnReloadSlideback_1_PC_STG44 WpnReloadSlideback_2_PC_STG44
  rumble rattle 0.4 speed=0.7 cells=left hold=70 release=40
event WpnReloadSlideForward_PC_STG44
  rumble hard 0.75 cells=left hold=70 release=90
  rumble thud 0.35 cells=right hold=60 release=70

# Pistols: Colt .45 and Mauser. Light in the hand.
event WpnReload_Colt_ClipOut
  rumble soft 0.3 cells=left hold=60 release=50
event WpnReload_Colt_ClipIn MAUSER_RLD_2_CLIPIN
  rumble hard 0.45 cells=left hold=60 release=60
  rumble soft 0.25 cells=right hold=50 release=50
event MAUSER_RLD_1_SLIDEOUT
  rumble rattle 0.35 speed=0.7 cells=left hold=60 release=40
event WpnReload_Colt_Slide MAUSER_RLD_3_SLIDEIN
  rumble hard 0.6 cells=left hold=60 release=70
  rumble soft 0.25 cells=right hold=50 release=60

# Rocket launchers and the MG 42.
event Reload_M18_2_lid_open WpnReload_OpenLid_PC_MG42
  rumble rattle 0.4 speed=0.5 cells=right hold=80 release=60
event Reload_M18_3_shell_in PZRSHREK_RLOAD_2_SHELLIN_ST
  rumble thud 0.8 cells=right hold=150 release=150
  rumble thud 0.5 cells=left at=80 hold=120 release=120
event Reload_M18_4_lid_close WpnReload_CloseLid_PC_MG42
  rumble hard 0.8 hold=80 release=100
event Reload_M18_5_handle_turn
  rumble rattle 0.4 speed=0.5 cells=right hold=140 release=80
event WpnReload_BulletsIn_PC_MG42
  rumble rattle 0.45 speed=0.6 cells=left hold=220 release=120
event WpnReload_BoltOut_PC_MG42
  rumble rattle 0.6 speed=0.6 cells=right hold=90 release=50
event WpnReload_BoltIn_PC_MG42
  rumble hard 0.85 cells=right hold=80 release=100
  rumble thud 0.45 cells=left at=30 hold=60 release=80

# Close combat: the left fist, or the gun in both hands.
event WpnMelee_Out_PC_Generic WpnMelee_In_PC_Generic
  rumble soft 0.4 hold=80 release=120
event WpnMelee_PC_Punch WpnMelee_PC_Bayonet WpnMelee_PC_Shotgun_Bayonet
  rumble hard 0.85 cells=left hold=100 release=130
  rumble thud 0.5 cells=right hold=90 release=120

# Lowering and raising the weapon, throwing, the detonator.
event BAR_RELOAD_1_WPNLOWER BAR_RELOAD_6_WPNRAISE Reload_M18_1_weapon_down Reload_M18_5_Wpn_up PZRSHREK_RLOAD_1_WPNDOWN PZRSHREK_RLOAD_3_WPNRAISE WpnReloadIn_PC_STG44 WpnReloadUp_PC_STG44
  rumble soft 0.25 hold=80 release=100
event Grenade_PC_Throw Grenade_PC_Throw_Alt
  rumble soft 0.45 cells=right hold=90 release=140
event WpnFire_Hellbox
  rumble rattle 0.5 speed=0.8 cells=right hold=120 release=80
