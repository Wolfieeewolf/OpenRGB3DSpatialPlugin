# V: a vase you spin, a vacuum that sucks the world in, a village whose buildings, people and
# lake pop up and get swallowed. top = sky, middle = vase / spout, bottom = the village.
scene V
on set.V
  bed     top=#0f3a14 mid=#42a64d bottom=#0f3a14 level=0.14 fade=1
  sweep   dir=up colour=#42a64d dur=1.0 width=0.6 level=0.8
on vase.intro
  sweep   dir=up colour=#1a7424 dur=0.8
roll vase.spin
  spinner colours=#00f7ff,#1a7424,#85d964,#1a7424 rps=0.2+1.5v inertia=0.5 hold=0.4 layer=middle blend=0.4
on vase.outro
  sweep   dir=down colour=#1a7424 dur=0.8
on vacuum.intro
  sweep   dir=up colour=#1d6426 dur=0.8
roll vacuum.suck.bg
  sweep   dir=in colour=#42a64d dur=0.5 width=0.5 level=0.2+0.4v
on village.appear.speck
on village.intro
  sweep   dir=out cells=bottom colour=#42a64d dur=1.0
on village.appear.building gap=0.08
  flash   cells=bottom+rand colour=#7483e8|#bc65c9|#de6f6f|#c3d96c|#64bcc8 dur=0.6 attack=0.05
on village.appear.person gap=0.08
  sparkle cells=bottom count=1 colour=#9cdfa4|#ffc8b6|#dbd18a dur=0.4
on village.appear.lake
  flash   cells=bottom colour=#008cff dur=0.8 attack=0.1
on village.swallow.building gap=0.08
  sweep   dir=in colour=#7483e8|#bc65c9|#de6f6f|#c3d96c|#64bcc8 dur=0.4 level=0.8
on village.swallow.person gap=0.08
  sweep   dir=in colour=#9cdfa4 dur=0.3 level=0.5
on village.swallow.object gap=0.1
  sweep   dir=in colour=#42a64d dur=0.3 level=0.4
on village.swallow.lake
  sweep   dir=in colour=#008cff dur=0.6
on vacuum.retract
  sweep   dir=down colour=#1d6426 dur=0.6
feel roll vacuum.suck.bg min=0.3
  fan     level=0.15+0.4v dur=0.3
feel on village.swallow.building gap=0.3
  rumble  wave=amBX_thud level=0.25 dur=0.08
feel on village.swallow.lake
  rumble  wave=amBX_quake level=0.3 dur=0.4
feel on vacuum.retract
  rumble  wave=amBX_thud level=0.3 dur=0.1
