# V: a vase on a potter's wheel; a vacuum cleaner whose mouth you steer: wind and light go with it;
# a village that grows, house by house in its own colour, and can be sucked up again.
scene V
on set.V
  sweep   dir=up colour=#42a64d dur=1.6 width=0.7 level=0.7
on vase.intro
  sweep   dir=up colour=#42a64d colour2=#1a7424 dur=1.4 width=0.7 level=0.7
roll vase.spin
  spinner colours=#00f7ff,#1a7424,#85d964,#1a7424 rps=0.05+0.4v inertia=0.5 hold=0.5 layer=middle blend=0.8 level=0.35+0.45v
on vase.outro
  sweep   dir=down colour=#1a7424 dur=1.4 width=0.7 level=0.7
on vacuum.intro
  sweep   dir=up colour=#3b9a46 dur=1.4 width=0.7 level=0.7
roll hook.spout
  spot    size=1 colour=#3b9a46 dur=0.9 level=0.5+0.3v
on vacuum.retract
  sweep   dir=down colour=#3b9a46 dur=1.2 width=0.7 level=0.6
on village.intro
  sweep   dir=out cells=bottom,middle colour=#42a64d dur=1.6 width=0.8 level=0.7
on village.appear.building gap=0.04
  flash   cells=bottom,middle near=0.7 colour=obj~#7483e8 dur=1.4 attack=0.2 level=0.85
on village.appear.person gap=0.06
  flash   cells=bottom nearx=0.5 colour=#9cdfa4 dur=0.9 level=0.6
on village.appear.lake
  flash   cells=bottom nearx=1.3 colour=#008cff dur=1.8 attack=0.4 level=0.8
on village.swallow.building gap=0.05
  spot    size=0.8 to=hook.spout colour=obj~#7483e8 dur=1.0 level=0.9
on village.swallow.person gap=0.05
  spot    size=0.5 to=hook.spout colour=#9cdfa4 dur=0.8 level=0.7
on village.swallow.object gap=0.1
  spot    size=0.6 to=hook.spout colour=#42a64d dur=0.8 level=0.3+0.4v
on village.swallow.lake
  spot    size=1.3 to=hook.spout colour=#008cff dur=1.6 level=0.9
on village.lake.touch gap=0.15
  ripple  from=at cells=bottom,middle colour=#008cff dur=1.2 speed=2 level=0.8
on village.building.tip gap=0.2
  spot    from=touch size=0.8 colour=#7483e8 dur=0.8 level=0.6

feel roll vase.spin min=0.15
  rumble  wave=amBX_soft level=0.05+0.15v speed=0.6+1.2v dur=0.2 pan=none
feel on vacuum.suck.bg.start
  rumble  wave=amBX_engine level=0.3 dur=0.5 speed=2 pan=hook.spout
feel roll hook.spout
  fan     level=0.4+0.3v dur=0.25
feel on vacuum.retract
  rumble  wave=amBX_thud level=0.25 dur=0.1 pan=none
feel on village.appear.building gap=0.2
  rumble  wave=amBX_hit level=0.12 dur=0.05
feel on village.swallow.building gap=0.2
  rumble  wave=amBX_thud level=0.3 dur=0.1 pan=hook.spout
feel on village.swallow.person gap=0.2
  rumble  wave=amBX_hit level=0.12 dur=0.05 pan=hook.spout
feel on village.swallow.lake
  rumble  wave=amBX_quake level=0.35 dur=0.6 pan=hook.spout
feel on village.building.tip gap=0.3
  rumble  wave=amBX_thud level=0.18 dur=0.08
