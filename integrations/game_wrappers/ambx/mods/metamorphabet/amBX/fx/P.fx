# P: coloured papers fold into a pinwheel: its blades turn round the room and it blows as hard as
# it spins; then a parade, every player heard and felt where they stand.
scene P
on set.P
  sweep   dir=up colour=#d149c8 dur=1.6 width=0.7 level=0.7
on paper.intro
  spin    colours=#d149c8,#e63939,#fff500,#24cb61,#007dff dur=2 turns=0.4 ease=both blend=0.6 level=0.7
roll paper.motion
  flash   cells=middle,top near=1.2 from=touch colour=#d149c8 dur=0.9 level=0.25+0.5v
on pinwheel.intro
  spin    colours=#d149c8,#e63939,#fff500,#24cb61,#007dff dur=2 turns=0.5 ease=up blend=0.5 level=0.7
roll hook.pinwheel
  spinner colours=#d149c8,#e63939,#fff500,#24cb61,#007dff rps=0.05+0.45v inertia=0.6 hold=0.6 blend=0.6 level=0.5+0.4v
on pinwheel.outro
  sweep   dir=down colour=#d149c8 dur=1.4 width=0.8 level=0.6
on phase.P.paradeIntro
  sweep   dir=lr colour=#5d6fc7 dur=2 width=0.8 level=0.7
on parade.drum gap=0.2
  flash   cells=bottom,middle nearx=0.9 colour=#992323 dur=0.8 level=0.85
on parade.horn.* gap=0.2
  flash   cells=middle,top nearx=0.9 colour=#feea53 dur=1.2 attack=0.15 level=0.85
on parade.cymbals gap=0.2
  spot    size=1.3 cells=top,middle colour=#d7b03b dur=1.4 level=0.9

feel on pinwheel.intro
  rumble  wave=amBX_soft level=0.15 dur=0.4 pan=none
feel roll paper.motion min=0.25
  fan     level=0.08+0.17v dur=0.2 pan=touch
feel roll hook.pinwheel min=0.1
  fan     level=0.15+0.65v dur=0.3 pan=none
feel on parade.drum gap=0.2
  rumble  wave=amBX_thud level=0.4 dur=0.09
feel on parade.horn.* gap=0.3
  fan     level=0.3 dur=0.2 release=0.4
feel on parade.cymbals gap=0.3
  rumble  wave=amBX_rattle level=0.3 dur=0.35 speed=2
