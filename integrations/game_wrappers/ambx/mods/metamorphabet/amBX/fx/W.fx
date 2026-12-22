# W: a wagon you push from side to side, wheels bumping on their own side; a walrus roars and
# claps; waves that swell through the room. bottom = wheels and water, middle = walrus.
scene W
on set.W
  sweep   dir=up colour=#79213c dur=1.6 width=0.7 level=0.7
on wagon.intro
  sweep   dir=lr cells=bottom,middle colour=#75379c dur=1.6 width=0.7 level=0.8
roll hook.wagon
  flash   cells=bottom,middle nearx=1.2 colour=#75379c dur=0.9 level=0.35+0.5v
on wagon.wheel.collide gap=0.15
  flash   cells=bottom nearx=0.9 colour=#5b217e dur=0.8 level=0.28+0.52v
on wagon.splash.* gap=0.2
  ripple  from=hook.wagon cells=bottom,middle colour=#00a3ff dur=1.2 speed=2.5 level=0.7
on walrus.intro
  sweep   dir=up colour=#848b9c dur=1.6 width=0.7 level=0.7
on walrus.head.appear
  spot    from=top size=1.3 colour=#848b9c dur=1.2 level=0.7
on walrus.flippers.appear
  flash   cells=left,right colour=#848b9c dur=1.2 attack=0.2 level=0.6
on walrus.roar
  ripple  from=middle+n colour=#ffffff dur=1.8 speed=2.2 attack=0.3 level=0.8
on walrus.flippers.clap gap=0.25
  flash   cells=front+middle colour=#c8cdd2 dur=0.7 level=0.8
on phase.W.waves
  bed     top=bg mid=#0084d9 bottom=#00a3ff level=0.22 fade=3
roll waves.bg
  chase   dir=lr cells=bottom,middle colour=#00a3ff dur=3 rate=0.3 width=1.0 level=0.25+0.45v

feel roll hook.wagon min=0.06
  rumble  wave=amBX_road level=0.08+0.32v speed=0.7+0.8v dur=0.2
feel on wagon.wheel.collide gap=0.15
  rumble  wave=amBX_thud level=0.12+0.23v dur=0.09
feel on walrus.roar
  rumble  wave=amBX_quake level=0.4 dur=0.7 pan=none
  fan     level=0.45 dur=0.5 attack=0.2 release=0.8 pan=none
feel on walrus.flippers.clap gap=0.25
  rumble  wave=amBX_hit level=0.35 dur=0.08 pan=none
feel on phase.W.waves
  fan     level=0.35 dur=1.5 attack=1.5 release=1.5 pan=none
# now and then a swell comes in underneath
feel roll waves.bg min=0.4 gap=5
  rumble  wave=amBX_quake level=0.06+0.16v dur=0.5 pan=none
