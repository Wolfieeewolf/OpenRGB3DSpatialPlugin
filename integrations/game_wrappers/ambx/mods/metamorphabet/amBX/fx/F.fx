# F: a foot grows, wiggles its toes and jumps; feathers grow; a propeller grows and it flies under
# the moon. top = feathers and moon, middle = propeller, bottom = foot.
scene F
on set.F
  sweep   dir=up colour=#3179de dur=1.6 width=0.7 level=0.7
on foot.grow
  sweep   dir=down cells=middle,bottom colour=#3179de colour2=#48e7f0 dur=1.4 width=0.7 level=0.8
on foot.wiggle.*
  sparkle cells=bottom count=5 colour=#48e7f0 dur=1.4 level=0.8
roll foot.bend
  flash   cells=bottom colour=#3890f5 dur=0.8 level=0.15+0.4v
# the game sends this all through the jump
on foot.jump gap=0.8
  sweep   dir=up cells=bottom,middle colour=#3890f5 dur=0.9 width=0.7 level=0.5
on foot.land gap=0.3
  ripple  from=c+bottom colour=#48e7f0 dur=0.9 speed=3 level=0.85
on feathers.grow
  sweep   dir=up cells=middle,top colour=#927dfa dur=1.4 width=0.7 level=0.8
roll feathers.ruffle
  flash   cells=top,middle near=1 from=touch colour=#927dfa dur=0.9 level=0.25+0.5v
on fan.grow
  sweep   dir=out cells=middle colour=#927dfa dur=1.2 width=0.7 level=0.8
roll hook.fan
  spinner colours=#927dfa,#fcfcfc,#927dfa,#3179de rps=0.1+0.35v inertia=0.6 hold=0.4 layer=middle blend=0.8 level=0.3+0.5v
on flying.bg
  bed     top=#bcfee1 mid=bg bottom=bg level=0.25 fade=2
  sweep   dir=down colour=#bcfee1 dur=2.4 width=0.8 level=0.5

feel on foot.wiggle.*
  rumble  wave=amBX_rattle level=0.12 dur=0.25
feel on foot.land gap=0.3
  rumble  wave=amBX_thud level=0.45 dur=0.12
feel roll feathers.ruffle min=0.2
  fan     level=0.1+0.25v dur=0.25 pan=touch
# the propeller's own wind: up as it spins up, down as it stops
feel roll hook.fan min=0.05
  fan     level=0.85v dur=0.3 pan=none
feel on flying.bg
  fan     level=0.45 dur=0.8 attack=0.5 release=1.2 pan=none
