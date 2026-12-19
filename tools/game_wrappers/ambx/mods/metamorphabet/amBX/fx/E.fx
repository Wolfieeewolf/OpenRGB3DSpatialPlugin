# E: eggs bounce and hatch, a mouth eats, an elephant stomps, flaps its ears and trumpets,
# a globe rolls. top = trumpet / sky, middle = bodies, bottom = stomps and bounces.
scene E
on set.E
  bed     top=#450000 mid=#ad333b bottom=#450000 level=0.14 fade=1
  sweep   dir=up colour=#ad333b dur=1.0 width=0.6 level=0.8
on egg.hatch.open
  ripple  from=middle+c colour=#fcfcfc dur=0.6 level=0.8
on egg.bounce gap=0.08
  flash   cells=bottom colour=#4e72de|#fcfcfc dur=0.25 level=0.2+0.6v
on eat.open
  flash   cells=front+middle colour=#f5dcdc dur=0.4
on eat.chomp.swallow
  flash   cells=middle colour=#ad333b dur=0.3 attack=0.01
  sweep   dir=away cells=middle colour=#ad333b dur=0.5 at=0.15 level=0.6
on elephant.intro
  sweep   dir=up colour=#791515 dur=1.0
on phase.E.elephant
  bed     top=#450000 mid=#791515 bottom=#1b0001 level=0.14 fade=1
on elephant.step.near gap=0.2
  ripple  from=bottom+c colour=#c1c1c1 dur=0.5 speed=4 level=0.9
on elephant.step.far gap=0.25
  flash   cells=bottom colour=#791515 dur=0.3 level=0.4
on elephant.ear.flap gap=0.2
  sweep   dir=lr cells=middle colour=#c1c1c1 dur=0.4 level=0.6
on elephant.roar.loud
  flash   cells=top,front colour=#fcfcfc dur=0.6 attack=0.03
roll elephant.roar.rolling
  flash   cells=front+top colour=#fcfcfc dur=0.3 level=0.2+0.5v
on phase.E.earth
  bed     top=#1dacfc mid=#138e50 bottom=#450000 level=0.15 fade=1.2
roll earth.roll
  chase   dir=lr cells=middle,bottom colour=#1dacfc dur=0.4 rate=0.8 level=0.25+0.5v
on earth.bounce
  ripple  from=bottom+c colour=#138e50 dur=0.5 level=0.8
feel on egg.bounce min=0.3 gap=0.2
  rumble  wave=amBX_thud level=0.12+0.3v dur=0.08
feel on eat.chomp.swallow
  rumble  wave=amBX_thud level=0.45 dur=0.12
feel on elephant.step.near gap=0.25
  rumble  wave=amBX_thud level=0.6 dur=0.15
feel on elephant.step.far gap=0.35
  rumble  wave=amBX_thud level=0.22 dur=0.08
feel on elephant.ear.flap gap=0.4
  fan     level=0.5 dur=0.1 release=0.4
feel on elephant.roar.loud
  fan     level=0.65 dur=0.5 release=0.6
  rumble  wave=amBX_quake level=0.45 dur=0.5
# the E letter's own tremble while it roars (v = 1 at the roar; breathing stays below min)
feel roll hook.tremble min=0.3
  rumble  wave=amBX_quake level=0.1+0.3v dur=0.3
feel roll elephant.roar.rolling min=0.3
  fan     level=0.2+0.45v dur=0.3
feel roll earth.roll min=0.2
  rumble  wave=amBX_road level=0.1+0.25v dur=0.2
feel on earth.bounce
  rumble  wave=amBX_thud level=0.4 dur=0.12
