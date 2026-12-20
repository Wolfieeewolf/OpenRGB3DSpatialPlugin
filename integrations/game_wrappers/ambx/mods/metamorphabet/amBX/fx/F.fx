# F: a foot grows, wiggles its toes and jumps; feathers grow; a fan grows and spins; it flies
# under the moon. top = feathers / moon, middle = fan, bottom = foot.
scene F
on set.F
  bed     top=#2c0136 mid=#3179de bottom=#2c0136 level=0.14 fade=1
  sweep   dir=up colour=#3179de dur=1.0 width=0.6 level=0.8
on foot.grow
  sweep   dir=up cells=bottom,middle colour=#3890f5 dur=0.8
on foot.wiggle.*
  sparkle cells=bottom count=4 colour=#48e7f0 dur=0.6
roll foot.bend
  flash   cells=bottom colour=#3890f5 dur=0.3 level=0.15+0.35v
on foot.jump gap=0.35
  sweep   dir=up cells=bottom,middle colour=#3890f5 dur=0.35 level=0.5
on foot.land gap=0.2
  ripple  from=bottom+c colour=#48e7f0 dur=0.45 speed=4 level=0.9
on feathers.grow
  sweep   dir=up colour=#927dfa dur=1.0
roll feathers.ruffle gap=0.15
  sparkle cells=top count=2 colour=#a998fa|#fcfcfc dur=0.4 level=0.3+0.5v
on fan.grow
  sweep   dir=out cells=middle colour=#927dfa dur=0.8
on fan.spin.start
  spin    colours=#927dfa,#fcfcfc,#927dfa,#fcfcfc dur=0.8 turns=1 ease=up layer=middle blend=0.3
roll fan.spin.loop
  spinner colours=#927dfa,#fcfcfc,#927dfa,#fcfcfc rps=0.4+2.2v inertia=0.6 hold=0.4 layer=middle blend=0.3
on flying.bg
  bed     top=#bcfee1 mid=#3179de bottom=#2c0136 level=0.14 fade=1.5
  sweep   dir=down colour=#bcfee1 dur=1.2 width=0.6 level=0.6
feel on foot.land gap=0.25
  rumble  wave=amBX_thud level=0.5 dur=0.12
feel roll feathers.ruffle min=0.3
  fan     level=0.12+0.25v dur=0.25
# the propeller's own blow strength (v eases up as it spins up, and down as it stops)
feel roll hook.fan min=0.05
  fan     level=0.9v dur=0.3
feel on fan.spin.start
  fan     level=0.45 dur=0.3 attack=0.2 release=0.4
feel on flying.bg
  fan     level=0.45 dur=0.6 attack=0.4 release=1.0
