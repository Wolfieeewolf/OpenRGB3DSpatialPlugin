# E: an egg bounces and hatches, the letter eats and roars, an elephant you can drag from side to
# side, a globe that rolls. Light, steps and rumble stay with the elephant.
# top = trumpet and sky, middle = bodies, bottom = stomps and bounces.
scene E
on set.E
  sweep   dir=up colour=#ad333b dur=1.6 width=0.7 level=0.7
roll hook.egg
  flash   cells=middle,bottom near=0.8 colour=#4e72de dur=0.8 level=0.35+0.45v
on egg.bounce min=0.15 gap=0.2
  spot    size=1 colour=#832a96 dur=0.7 level=0.25+0.5v
on egg.hatch.open
  ripple  from=hook.egg colour=#4e72de colour2=#fcfcfc dur=1.2 speed=2.5 level=0.9
on eat.open
  flash   cells=front+middle,front+top colour=#f5dcdc dur=0.9 attack=0.2 level=0.6
on eat.close
  flash   cells=front+middle colour=#ad333b dur=0.7 level=0.6
on eat.chomp.swallow
  sweep   dir=away cells=middle colour=#ad333b dur=1.2 width=0.6 level=0.8
on elephant.intro
  sweep   dir=up colour=#ad333b colour2=#791515 dur=1.6 width=0.8 level=0.7
roll hook.elephant
  flash   cells=middle,bottom nearx=1.1 colour=#7e2020 dur=0.9 level=0.4+0.4v
on elephant.step.near gap=0.2
  flash   cells=bottom nearx=0.9 from=hook.elephant colour=#c1c1c1 dur=0.7 level=0.28+0.52v
on elephant.step.far gap=0.2
  flash   cells=bottom+centre,bottom+back nearx=0.9 from=hook.elephant depth=1 colour=#c1c1c1 dur=0.6 level=0.14+0.26v
on elephant.ear.flap gap=0.3
  flash   cells=top,middle nearx=0.9 from=hook.elephant colour=#ad333b dur=0.7 level=0.6
on elephant.roar.loud
  ripple  from=hook.elephant colour=#fcfcfc dur=1.6 speed=2.5 attack=0.25 level=0.85
on elephant.roar.soft
  ripple  from=hook.elephant colour=#c1c1c1 dur=1.2 speed=2.5 attack=0.2 level=0.5
on phase.E.earth
  bed     top=#1dacfc mid=#1dacfc bottom=#138e50 level=0.25 fade=1.5
roll hook.globe
  flash   cells=middle,bottom near=1.2 colour=#1dacfc dur=1.0 level=0.5+0.4v
roll earth.roll
  chase   dir=lr cells=bottom colour=#138e50 dur=1.0 rate=0.7 width=0.8 level=0.2+0.4v
on earth.bounce
  ripple  from=hook.globe colour=#138e50 dur=1.0 speed=3 level=0.8

feel on egg.bounce min=0.25 gap=0.2
  rumble  wave=amBX_thud level=0.1+0.25v dur=0.08
feel on egg.hatch.open
  rumble  wave=amBX_crash level=0.25 dur=0.2 pan=hook.egg
feel roll egg.roll min=0.2
  rumble  wave=amBX_road level=0.05+0.15v dur=0.2 pan=hook.egg
feel on eat.close
  rumble  wave=amBX_hit level=0.25 dur=0.08 pan=none
feel on eat.chomp.swallow
  rumble  wave=amBX_thud level=0.4 dur=0.12 pan=none
feel on elephant.step.near gap=0.25
  rumble  wave=amBX_thud level=0.21+0.39v dur=0.15 pan=hook.elephant
feel on elephant.step.far gap=0.3
  rumble  wave=amBX_thud level=0.09+0.16v dur=0.1 pan=hook.elephant
# dragging the elephant: the weight slides across the room with it
feel roll hook.elephant min=0.06
  rumble  wave=amBX_quake level=0.12+0.4v dur=0.2
feel on elephant.ear.flap gap=0.4
  fan     level=0.45 dur=0.12 release=0.5 pan=hook.elephant
feel on elephant.roar.loud
  fan     level=0.6 dur=0.5 release=0.7 pan=none
  rumble  wave=amBX_quake level=0.45 dur=0.6 pan=hook.elephant
feel on elephant.roar.soft
  fan     level=0.3 dur=0.3 release=0.6 pan=hook.elephant
# the letter's own tremble while it roars (v = 1 at the roar; breathing stays below min)
feel roll hook.tremble min=0.3
  rumble  wave=amBX_quake level=0.1+0.3v dur=0.3 pan=none
feel roll elephant.roar.rolling min=0.3
  fan     level=0.15+0.4v dur=0.3 pan=hook.elephant
feel roll earth.roll min=0.15
  rumble  wave=amBX_road level=0.1+0.25v dur=0.2 pan=hook.globe
feel on earth.bounce
  rumble  wave=amBX_thud level=0.4 dur=0.12 pan=hook.globe
