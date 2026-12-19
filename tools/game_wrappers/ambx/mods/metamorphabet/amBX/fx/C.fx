# C: a cone rolls and bounces, spins, becomes a car (siren, honk, bounce), a caterpillar drives.
# top = siren, middle = car body / headlights at the front, bottom = wheels and bounces.
scene C
on set.C
  bed     top=#01334a mid=#03d3fc bottom=#01334a level=0.14 fade=1
  sweep   dir=up colour=#03d3fc dur=1.0 width=0.6 level=0.8
on cone.transform.*
  sweep   dir=up cells=middle colour=#03d3fc dur=0.5
roll cone.roll
  chase   dir=lr cells=bottom colour=#03d3fc dur=0.4 rate=1.2 level=0.2+0.5v
on cone.roll.tick
on cone.bounce gap=0.12
  ripple  from=bottom+c colour=#03d3fc dur=0.4 speed=4 level=0.8
on phase.C.spin
  spin    colours=#03d3fc,#2795da,#78dfff dur=P turns=3 ease=both layer=middle blend=0.4 level=0.7
on car.transform
  sweep   dir=up colour=#2795da dur=0.8
on phase.C.car
  bed     top=#0b283b mid=#277fc3 bottom=#0f1624 level=0.13 fade=1
on car.siren.intro
  orbit   layer=top colour=#2795da dur=1.2 turns=2 tail=0.4
roll car.siren.press
  orbit   layer=top colour=#2795da dur=0.4 turns=1 tail=0.4 level=0.8
on car.honk gap=0.15
  flash   cells=front+middle colour=#eafa9d dur=0.35 attack=0.01
on car.bounce gap=0.08
  flash   cells=bottom colour=#2290d5 dur=0.3 level=0.25+0.6v
roll car.running
on caterpillar.emerge
  sweep   dir=lr cells=middle colour=#97ad7b dur=0.8
on caterpillar.touch
  flash   cells=middle colour=#c1cc9b dur=0.3
on caterpillar.release
  ripple  from=middle+c colour=#729362 dur=0.4 level=0.6
feel on cone.bounce gap=0.25
  rumble  wave=amBX_thud level=0.3 dur=0.1
feel roll cone.roll min=0.3
  rumble  wave=amBX_road level=0.08+0.2v dur=0.2
feel on grab.Car
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel on car.honk gap=0.3
  rumble  wave=amBX_thud level=0.25 dur=0.08
feel on car.bounce min=0.25 gap=0.18
  rumble  wave=amBX_thud level=0.15+0.35v dur=0.1
feel on caterpillar.touch
  rumble  wave=amBX_hit level=0.15 dur=0.06
