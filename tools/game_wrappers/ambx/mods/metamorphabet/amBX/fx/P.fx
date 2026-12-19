# P: paper shapes fold and fly, a pinwheel you blow / spin, a parade marches past
# (drum, horn on the right, cymbals). top = cymbals, middle = pinwheel, bottom = drum.
scene P
on set.P
  bed     top=#2a0f28 mid=#d149c8 bottom=#2a0f28 level=0.14 fade=1
  sweep   dir=up colour=#d149c8 dur=1.0 width=0.6 level=0.8
on paper.intro
  sweep   dir=up colour=#d149c8|#e63939|#fff500|#24cb61|#007dff dur=0.8
roll paper.motion
  sparkle cells=middle,top count=2 colour=#d149c8|#e63939|#fff500|#24cb61|#007dff dur=0.4 level=0.3+0.5v
on pinwheel.intro
  sweep   dir=out cells=middle colour=#fff500 dur=0.8
roll pinwheel.spin.rolling
  spinner colours=#d149c8,#e63939,#fff500,#24cb61,#007dff rps=0.2+2.2v inertia=0.6 hold=0.4 blend=0.3
on pinwheel.spin.tick
on pinwheel.outro
  sweep   dir=down colour=#d149c8 dur=0.8
on phase.P.paradeIntro
  bed     top=#203566 mid=#5d6fc7 bottom=#2a0f28 level=0.13 fade=1.2
roll parade.bg
on parade.drum gap=0.15
  flash   cells=bottom colour=#fefefe dur=0.25 attack=0.01 level=0.8
on parade.horn.right gap=0.2
  flash   cells=right colour=#feea53 dur=0.6 attack=0.03
on parade.cymbals gap=0.2
  flash   cells=top colour=#f9ce61 dur=0.5 attack=0.01
  sparkle cells=top count=4 colour=#ffffff dur=0.5
# the pinwheel's own spin speed
feel roll hook.pinwheel min=0.15
  fan     level=0.2+0.6v dur=0.3
feel on parade.drum gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.08
feel on parade.cymbals gap=0.3
  rumble  wave=amBX_rattle level=0.3 dur=0.25
