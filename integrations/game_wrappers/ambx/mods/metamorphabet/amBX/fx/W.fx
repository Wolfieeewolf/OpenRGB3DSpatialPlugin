# W: a wagon rolls and bumps, a walrus roars and claps its flippers, waves roll in.
# top = sky, middle = walrus, bottom = wheels / water.
scene W
on set.W
  bed     top=#580142 mid=#79213c bottom=#580142 level=0.14 fade=1
  sweep   dir=up colour=#79213c dur=1.0 width=0.6 level=0.8
on wagon.intro
  sweep   dir=lr cells=bottom,middle colour=#75379c dur=0.8
roll wagon.roll.rolling
  chase   dir=lr cells=bottom colour=#75379c dur=0.4 rate=1.2 level=0.2+0.45v
on wagon.roll.tick
on wagon.wheel.collide gap=0.12
  flash   cells=bottom colour=#ffffff dur=0.15 attack=0.01 level=0.6
on wagon.splash.low gap=0.15
  sparkle cells=bottom count=2 colour=#00a3ff dur=0.4
on walrus.intro
  sweep   dir=up colour=#848b9c dur=0.9
on walrus.head.appear
  flash   cells=middle colour=#848b9c dur=0.5
on walrus.flippers.appear
  flash   cells=left+middle,right+middle colour=#848b9c dur=0.5
on phase.W.walrus
  bed     top=#580142 mid=#656c7e bottom=#2e3139 level=0.13 fade=1
on walrus.roar
  flash   cells=front,middle colour=#ffffff dur=0.6 attack=0.05 level=0.8
on walrus.flippers.clap gap=0.15
  flash   cells=middle colour=#ffffff dur=0.15 attack=0.01
on phase.W.waves
  bed     top=#580142 mid=#0084d9 bottom=#00a3ff level=0.13 fade=1.5
on waves.intro
  sweep   dir=away cells=bottom,middle colour=#00a3ff dur=1.0 width=0.6
roll waves.bg
  chase   dir=away cells=bottom,middle colour=#00a3ff dur=0.5 rate=0.5 width=0.5 level=0.15+0.35v
feel roll wagon.roll.rolling min=0.2
  rumble  wave=amBX_road level=0.08+0.22v dur=0.2
feel on wagon.wheel.collide gap=0.25
  rumble  wave=amBX_thud level=0.3 dur=0.08
feel on walrus.roar
  rumble  wave=amBX_quake level=0.4 dur=0.5
  fan     level=0.45 dur=0.4 release=0.6
feel on walrus.flippers.clap gap=0.25
  rumble  wave=amBX_hit level=0.35 dur=0.08
