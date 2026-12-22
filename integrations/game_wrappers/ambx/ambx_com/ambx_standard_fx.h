// SPDX-License-Identifier: GPL-2.0-or-later
// The standard effects: what common game events feel like in every game. Same text
// format as a kit's .fx file (kits/moha/moha.fx explains it), and a kit can replace any.
#ifndef OPENRGB_AMBX_STANDARD_FX_H
#define OPENRGB_AMBX_STANDARD_FX_H

namespace AmbxFeel
{
constexpr char kStandardFx[] = R"fx(
event fire_rifle
  rumble shot 0.85 speed=0.3 hold=120 release=150
  light #ffc860 0.7 hold=40 release=160 cells=front

event fire_pistol
  rumble shot 0.7 speed=0.3 hold=100 release=120
  light #ffc860 0.55 hold=30 release=130 cells=front

event fire_submachinegun
  rumble shot 0.75 speed=0.3 hold=90 release=90
  light #ffc860 0.5 hold=25 release=90 cells=front

event fire_mounted_machinegun
  rumble shot 0.85 speed=0.3 hold=90 release=100
  light #ffc860 0.6 hold=30 release=100 cells=front

event fire_shotgun
  rumble hard 1 speed=0.3 hold=180 release=250
  light #ffc860 0.9 hold=50 release=220 cells=front

event fire_weapon
  rumble shot 0.8 speed=0.3 hold=110 release=140
  light #ffc860 0.6 hold=40 release=150 cells=front

event fire_grenade_launcher
  rumble thud 0.95 speed=0.3 hold=160 release=250
  light #ffc860 0.7 hold=40 release=200 cells=front

event swing
  rumble hard 0.45 speed=0.3 hold=70 release=130

event swing_heavy
  rumble hard 0.8 speed=0.3 hold=130 release=220

event hit_normal
  rumble hit 0.85 speed=0.3 hold=200 release=250
  light #ff1800 0.6 hold=80 release=300

event hit_double
  rumble hit 1 speed=0.3 hold=260 release=300
  light #ff1800 0.8 hold=100 release=400

event hit_severe
  rumble explosion 1 speed=0.3 hold=400 release=500
  light #ff1800 1 hold=120 release=600
  fan 0.5 hold=200 release=600

event player_death
  rumble explosion 1 speed=0.3 hold=400 release=800
  light #ff1800 1 hold=400 release=2000
  fan 0.3 hold=200 release=1200

event jump
  fan 0.45 attack=100 hold=150 release=350

event falling_start until falling_stop
  fan 0.8 attack=500 release=400

event landed
  rumble thud 0.7 speed=0.3 hold=120 release=180

event landed_hard
  rumble thud 0.95 speed=0.3 hold=200 release=250
  light #000000 0.35 hold=80 release=250

event sprint_start until sprint_stop
  fan 0.35 attack=600 release=800 from=movement

event gallop_start until gallop_stop
  fan 0.55 attack=700 release=900 from=movement
  rumble road 0.3 speed=0.4 attack=300 release=300

event flying_start until flying_stop
  fan 0.7 attack=1000 release=1500
  rumble road 0.35 speed=0.5 attack=1000 release=1500

event parachute_jump_start until parachute_jump_stop
  fan 1 attack=800 release=1500
  rumble road 0.35 speed=0.3 attack=500 release=600

event parachute_jump_stop
  rumble thud 0.95 speed=0.3 hold=160 release=250

event weapon_upgrade
  light #ffb400 0.8 attack=200 hold=300 release=700
  rumble soft 0.6 speed=0.4 hold=200 release=250
)fx";
} // namespace AmbxFeel

#endif
