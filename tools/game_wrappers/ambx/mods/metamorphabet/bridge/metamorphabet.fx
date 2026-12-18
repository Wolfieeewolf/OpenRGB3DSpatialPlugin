# Metamorphabet amBX effects. Edited live: the bridge reloads this file when it is saved.
#
# Lights follow the game window itself (3x3 zones of what is on screen), so colours are
# the game's own. Sounds mostly drive rumble and fans; only a few big moments touch the
# lights, as short accents on top of the screen colours.
#
#   on   <pattern>   one-shot sound event, "phase.<letter>.<phase>" or "set.<letter>"
#   roll <pattern>   sustained sound, resent every ~100 ms while it plays (v = loudness)
#   First matching block wins, so specific rules go above general ones.
#
# Steps (key=value; numbers can use v, e.g. 0.2+0.6v; "P" = this phase's length, 0.5P = half):
#   fan     level= dur=
#   rumble  wave= level= speed= dur=     (amBX_boing crash engine explosion hit quake
#                                         rattle road shot thud thunder)
#   flash   cells= colour= dur= level= attack=
#   ripple  from= colour= dur= speed= level=
#   sweep   dir=lr|rl|up|down|out|in colour= dur= level=
#   sparkle count= colour= dur= level=
#   orbit   colour= dur= turns= tail= dir=cw|ccw
#   ambient colour= level= hold=         (tints the room over the screen colours)
#   any step: at=<s> delay, repeat=<n> every=<s>
# cells: all top mid bottom left right ring nw n ne w c e sw s se rand step
# colours: self | accent | white | <palette name> | #rrggbb ; "a~b" = a, else b
#
# Rumble feel: thud = impact, boing = bouncy, hit = sharp tap, rattle = buzz/creak,
# quake = big low shake, road/engine = continuous, crash/explosion = hard hits.

# ================================================================ big moments (lights too)
on portal.explode*
  flash   cells=all colour=white dur=0.35 level=0.5 attack=0.02
  fan     level=1 dur=0.9
  rumble  wave=amBX_explosion level=0.9 dur=0.5
  rumble  wave=amBX_boing level=0.3 dur=0.3 at=0.6
on letter.knock.thunderclap
  flash   cells=all colour=white dur=0.12 attack=0.01
  flash   cells=top colour=#c8d8ff dur=0.5 at=0.2 level=0.6
  rumble  wave=amBX_thunder level=1 dur=1.4
on quake.burst
  flash   cells=all colour=white dur=0.2 level=0.5
  rumble  wave=amBX_quake level=1 dur=1.2
on zoom.zooming
  fan     level=1 dur=1.5
  rumble  wave=amBX_road level=0.5 speed=2 dur=1.5

# ================================================================ navigation / menu
on portal.expand*
  fan     level=0.3 dur=1.0
  fan     level=0.7 dur=0.4 at=0.8
on letter.pop*
  rumble  wave=amBX_boing level=0.35 dur=0.2
on label.appear
  rumble  wave=amBX_hit level=0.15 dur=0.08

# ================================================================ A
on phase.A.antlerGrow
  rumble  wave=amBX_rattle level=0.25 speed=0.6 dur=P
on shrug
  rumble  wave=amBX_boing level=0.3 dur=0.15
on arch.transform
  rumble  wave=amBX_rattle level=0.3 speed=0.5 dur=0.6
on amble.footStep
  rumble  wave=amBX_thud level=0.45 dur=0.12
on bird.launch
  fan     level=0.7 dur=0.6
on bird.flap.individual
  fan     level=0.5 dur=0.25
roll bird.flap*
  fan     level=0.3+0.5v dur=0.3

# ================================================================ B
roll beard.rustle
  fan     level=0.2+0.4v
on beak.emerge
  rumble  wave=amBX_boing level=0.4 dur=0.2
on beak.open
  rumble  wave=amBX_hit level=0.2 dur=0.1
on butterfly.flap
  fan     level=0.6 dur=0.3
roll bug.swarm
  fan     level=0.25+0.4v
  rumble  wave=amBX_rattle level=0.15+0.2v speed=3 dur=0.3

# ================================================================ C
on phase.C.blendToSpin
  fan     level=0.3 dur=0.5P
  fan     level=0.7 dur=0.5P at=0.5P
  rumble  wave=amBX_engine level=0.15 speed=2 dur=P
on phase.C.introCar
  rumble  wave=amBX_engine level=0.4 dur=P
on phase.C.zoomCar
  fan     level=1 dur=P
  rumble  wave=amBX_road level=0.7 dur=P
on cone.bounce
  rumble  wave=amBX_thud level=0.4 dur=0.15
roll cone.roll
  rumble  wave=amBX_road level=0.15+0.3v dur=0.3
on car.honk
  rumble  wave=amBX_hit level=0.4 speed=1.5 dur=0.2
on car.bounce
  rumble  wave=amBX_thud level=0.6 dur=0.2
roll car.running
  rumble  wave=amBX_engine level=0.25+0.4v speed=1+v
  fan     level=0.2+0.5v
on car.siren*
  flash   cells=left colour=#ff0000 dur=0.25 attack=0.01 level=0.6 repeat=4 every=0.5
  flash   cells=right colour=#0040ff dur=0.25 attack=0.01 level=0.6 repeat=4 every=0.5 at=0.25

# ================================================================ D
on door.knock
  rumble  wave=amBX_thud level=0.6 dur=0.1
on door.open
  fan     level=0.5 dur=1.2
on daydream.transform
  fan     level=0.5 dur=1
roll daydream.squish
  rumble  wave=amBX_boing level=0.2+0.3v dur=0.2
roll daydream.*
  fan     level=0.15+0.3v

# ================================================================ E
on elephant.intro
  rumble  wave=amBX_quake level=0.6 dur=0.8
on elephant.step.near
  rumble  wave=amBX_thud level=0.9 dur=0.25
on elephant.step.far
  rumble  wave=amBX_thud level=0.5 dur=0.15
on elephant.ear.flap
  fan     level=0.8 dur=0.5
on elephant.roar.loud
  rumble  wave=amBX_crash level=1 dur=1
  fan     level=1 dur=1
on elephant.roar.soft
  rumble  wave=amBX_quake level=0.4 dur=0.5
  fan     level=0.5 dur=0.5
roll elephant.roar.rolling
  rumble  wave=amBX_quake level=0.3+0.6v
  fan     level=0.4+0.6v
on egg.bounce
  rumble  wave=amBX_boing level=0.4 dur=0.15
on egg.hatch.open
  rumble  wave=amBX_hit level=0.4 dur=0.15
roll earth.roll
  rumble  wave=amBX_road level=0.2+0.4v
on earth.bounce
  rumble  wave=amBX_thud level=0.6 dur=0.2
on eat.close
  rumble  wave=amBX_hit level=0.4 dur=0.1
on eat.chomp*
  rumble  wave=amBX_hit level=0.5 dur=0.1 repeat=3 every=0.18

# ================================================================ F
on foot.jump
  fan     level=0.5 dur=0.4
on foot.land
  rumble  wave=amBX_thud level=0.7 dur=0.2
roll foot.bend
  rumble  wave=amBX_rattle level=0.1+0.2v speed=0.5
roll feathers.ruffle
  fan     level=0.3+0.4v
on fan.spin.start
  fan     level=0.6 dur=0.6
roll fan.spin.loop
  fan     level=0.5+0.5v
roll flying.bg
  fan     level=0.5+0.4v

# ================================================================ G
on guitar.strum
  rumble  wave=amBX_hit level=0.35 speed=2 dur=0.25
on guitar.bounce
  rumble  wave=amBX_boing level=0.4 dur=0.2
roll flower.rustle
  fan     level=0.2+0.4v
roll ghosts.motion
  fan     level=0.15+0.3v

# ================================================================ H to Z (first pass)
on hand.transform
  rumble  wave=amBX_rattle level=0.3 dur=0.6
on hole.open
  fan     level=0.4 dur=0.4
roll iceberg.move
  rumble  wave=amBX_rattle level=0.2+0.3v speed=0.5
on igloo.zoom
  fan     level=0.6 dur=0.8
on ball.bounce
  rumble  wave=amBX_boing level=0.5 dur=0.2
on ball.deflate
  fan     level=0.6 dur=0.6
on jellyfish.pulse
  fan     level=0.3 dur=0.5
on jiggle.snap
  rumble  wave=amBX_hit level=0.5 dur=0.15
roll jiggle.vibrate
  rumble  wave=amBX_rattle level=0.3+0.5v speed=4
on juggle.catch
  rumble  wave=amBX_hit level=0.25 dur=0.08
on kettle.whistle
  fan     level=0.8 dur=1.0
on kettle.boil
  rumble  wave=amBX_rattle level=0.3 speed=3 dur=0.8
on kettle.lid.bounce
  rumble  wave=amBX_hit level=0.3 dur=0.08
on knight.step
  rumble  wave=amBX_thud level=0.6 dur=0.15
on knight.visor.hit
  rumble  wave=amBX_hit level=0.7 dur=0.15
on kaleidoscope.spin
  fan     level=0.4 dur=0.6
on log.launch
  fan     level=0.7 dur=0.6
on log.bounce
  rumble  wave=amBX_thud level=0.6 dur=0.2
roll log.roll
  rumble  wave=amBX_road level=0.2+0.3v
on lazy.snore
  fan     level=0.25 dur=1.2
on lizard.step
  rumble  wave=amBX_thud level=0.3 dur=0.1
on march.step
  rumble  wave=amBX_thud level=0.6 dur=0.12
on monster.mouth.open
  rumble  wave=amBX_quake level=0.6 dur=0.6
  fan     level=0.6 dur=0.6
on monster.move
  rumble  wave=amBX_thud level=0.5 dur=0.2
on mouth.tooth.*
  rumble  wave=amBX_hit level=0.4 dur=0.1
on neck.kids.scream
  fan     level=0.8 dur=0.6
on neck.creak
  rumble  wave=amBX_rattle level=0.3 speed=0.4 dur=0.4
on nose.inflate
  fan     level=0.5 dur=0.6
on nose.deflate
  fan     level=0.8 dur=0.8
on orange.bounce
  rumble  wave=amBX_boing level=0.4 dur=0.15
on orange.squash
  rumble  wave=amBX_thud level=0.5 dur=0.15
roll orange.roll
  rumble  wave=amBX_road level=0.2+0.3v
on orbit.collapse
  rumble  wave=amBX_crash level=0.6 dur=0.4
on ostrich.step
  rumble  wave=amBX_thud level=0.5 dur=0.12
roll pinwheel.spin.rolling
  fan     level=0.4+0.6v
on parade.drum
  rumble  wave=amBX_thud level=0.6 dur=0.1
on parade.cymbals
  rumble  wave=amBX_rattle level=0.4 speed=4 dur=0.3
on duck.footstep
  rumble  wave=amBX_thud level=0.25 dur=0.08
on quack.big
  rumble  wave=amBX_crash level=0.8 dur=0.6
  fan     level=0.7 dur=0.5
roll quake.tremble
  rumble  wave=amBX_quake level=0.3+0.6v
on quilt.snap
  rumble  wave=amBX_hit level=0.4 dur=0.1
roll rain.rolling
  fan     level=0.2+0.3v
  rumble  wave=amBX_rattle level=0.1+0.15v speed=5
on robot.step
  rumble  wave=amBX_thud level=0.7 dur=0.15
on robot.collision
  rumble  wave=amBX_crash level=0.8 dur=0.4
on robot.leg.compress
  rumble  wave=amBX_hit level=0.3 dur=0.1
roll snake.motion
  rumble  wave=amBX_road level=0.15+0.2v speed=0.6
on sock.tug
  rumble  wave=amBX_hit level=0.3 dur=0.1
on phase.T.treeGrow
  rumble  wave=amBX_rattle level=0.2 speed=0.4 dur=P
on table.dish.break
  rumble  wave=amBX_crash level=0.6 dur=0.3
on telescope.spin
  fan     level=0.4 dur=0.5
on umbrella.open
  fan     level=0.7 dur=0.4
on upwards.cloud.poof
  fan     level=0.5 dur=0.3
roll upwards.bg
  fan     level=0.4
on underwear.bounce
  rumble  wave=amBX_boing level=0.4 dur=0.15
roll vacuum.suck.bg
  fan     level=0.9
  rumble  wave=amBX_engine level=0.3 speed=2
on vase.spin
  fan     level=0.3 dur=0.5
on village.building.tip
  rumble  wave=amBX_thud level=0.5 dur=0.2
roll wagon.roll.rolling
  rumble  wave=amBX_road level=0.2+0.4v
on wagon.wheel.collide
  rumble  wave=amBX_thud level=0.5 dur=0.15
on wagon.splash.low
  fan     level=0.4 dur=0.4
on walrus.roar
  rumble  wave=amBX_quake level=0.8 dur=0.8
  fan     level=0.8 dur=0.8
on walrus.flippers.clap
  rumble  wave=amBX_hit level=0.5 dur=0.1
roll waves.bg
  fan     level=0.3+0.2v
on xray.bone.large.touch
  rumble  wave=amBX_thud level=0.4 dur=0.12
on xray.bone.small.touch
  rumble  wave=amBX_hit level=0.25 dur=0.08
on yoyo.tug
  rumble  wave=amBX_hit level=0.35 dur=0.1
on yoyo.spin
  fan     level=0.4 dur=0.5
on zebra.teeth.clack
  rumble  wave=amBX_hit level=0.4 dur=0.1
on zebra.move
  rumble  wave=amBX_thud level=0.4 dur=0.15
on zoom.kid.swoop
  fan     level=0.8 dur=0.5
on zoom.kid.yell
  fan     level=0.5 dur=0.4

# ================================================================ catch-alls (no lights)
on *step*
  rumble  wave=amBX_thud level=0.4 dur=0.12
on *bounce*
  rumble  wave=amBX_boing level=0.35 dur=0.15
on *collide*
  rumble  wave=amBX_thud level=0.5 dur=0.15
on *.transform*
  rumble  wave=amBX_rattle level=0.2 speed=0.6 dur=0.4
