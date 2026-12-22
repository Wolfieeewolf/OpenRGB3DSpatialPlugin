# C: a cone rolls and bounces, spins, becomes a car (siren, honk, bounce); honk and a caterpillar
# looks out. top = siren, middle = car and headlights in front, bottom = wheels and bounces.
scene C
on set.C
  sweep   dir=up colour=#03d3fc dur=1.6 width=0.7 level=0.7
on cone.transform.*
  sweep   dir=out cells=middle colour=#03d3fc dur=1.0 width=0.7 level=0.6
roll cone.roll
  flash   cells=bottom,middle nearx=1 from=touch colour=#03d3fc dur=0.8 level=0.2+0.55v
on cone.bounce gap=0.2
  ripple  from=c+bottom colour=#03d3fc dur=0.8 speed=3.5 level=0.3+0.5v
on phase.C.spin
  spin    colours=#03d3fc,#154257,#78dfff,#154257 dur=P turns=2 ease=both blend=0.8 level=0.7
on car.transform
  sweep   dir=toward colour=#277fc3 dur=1.4 width=0.7 level=0.7
on phase.C.car
  bed     top=bg mid=#277fc3 bottom=#0f1624 level=0.22 fade=1.5
on car.siren.intro
  orbit   layer=top colour=#2795da dur=2.4 turns=1.5 tail=0.6 level=0.7
roll car.siren.press
  orbit   layer=top colour=#2795da dur=1.2 turns=1 tail=0.6 level=0.9
on car.honk gap=0.3
  flash   cells=front+middle,front+bottom colour=#eafa9d dur=1.0 attack=0.08 level=0.9
on car.bounce gap=0.25
  flash   cells=bottom colour=#2290d5 dur=0.7 level=0.2+0.5v
on caterpillar.emerge
  sweep   dir=up cells=middle,top colour=#c1cc9b dur=1.2 width=0.7 level=0.8
on caterpillar.touch gap=0.2
  spot    from=touch size=1 colour=#c1cc9b dur=0.8 level=0.8
on caterpillar.release
  spot    size=1.2 colour=#c25817 dur=0.9 level=0.6

feel on cone.bounce gap=0.25
  rumble  wave=amBX_thud level=0.12+0.25v dur=0.1
feel roll cone.roll min=0.2
  rumble  wave=amBX_road level=0.08+0.22v dur=0.2 pan=touch
feel on phase.C.spin
  fan     level=0.4 dur=1.2 attack=1.0 release=1.0 pan=none
feel on phase.C.zoomCar
  rumble  wave=amBX_engine level=0.3 dur=0.9 speed=1.6 pan=none
  fan     level=0.45 dur=0.6 attack=0.3 release=0.8 pan=none
feel on car.siren.press.start
  rumble  wave=amBX_soft level=0.15 dur=0.3
feel on car.honk gap=0.3
  rumble  wave=amBX_soft level=0.35 dur=0.18 speed=2 pan=none
feel on car.bounce min=0.25 gap=0.2
  rumble  wave=amBX_thud level=0.1+0.35v dur=0.1
feel on caterpillar.emerge
  rumble  wave=amBX_rattle level=0.15 dur=0.4
feel on caterpillar.touch
  rumble  wave=amBX_hit level=0.15 dur=0.06
