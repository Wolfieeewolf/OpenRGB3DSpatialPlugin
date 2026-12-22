# O: an orange to squash and roll, a solar system where every planet has its colour and place, an
# ostrich. top/middle = planets, bottom = the orange and feet.
scene O
on set.O
  sweep   dir=up colour=#df9c07 dur=1.6 width=0.7 level=0.7
on orange.emerge
  sweep   dir=up colour=#c43b00 dur=1.4 width=0.7 level=0.8
roll hook.orange
  flash   cells=middle,bottom near=1.1 colour=#c43b00 dur=0.9 level=0.45+0.4v
on orange.bounce gap=0.2
  flash   cells=bottom nearx=1.3 from=hook.orange colour=#df9c07 dur=0.8 level=0.25+0.5v
on orbit.intro
  sweep   dir=out colour=#ffcf24 dur=2 width=0.8 level=0.8
on phase.O.orbit
  bed     top=black mid=#ffcf24 bottom=black level=0.12 fade=2
roll hook.planet.*
  spot    size=0.6 colour=obj~#ffcf24 dur=0.9 level=0.45+0.4v
on hook.planet.grab
  ripple  from=at colour=obj~#ffcf24 dur=1.4 speed=2.5 attack=0.2 level=0.7
on orbit.collapse gap=0.4
  sweep   dir=in colour=#ffcf24 dur=1.0 width=0.7 level=0.6
on phase.O.ostrich
  bed     colour=bg level=0.2 fade=1.5
  sweep   dir=up colour=#fe980a dur=1.4 width=0.7 level=0.7
on ostrich.step gap=0.15
  flash   cells=bottom nearx=0.9 colour=#fe980a dur=0.7 level=0.28+0.52v
on orange.ostrich.collision gap=0.3
  spot    from=hook.orange size=1.3 colour=#c43b00 dur=0.9 level=0.32+0.59v

feel roll orange.squash min=0.15
  rumble  wave=amBX_boing level=0.1+0.25v dur=0.2 pan=touch
feel roll orange.roll min=0.15
  rumble  wave=amBX_road level=0.08+0.25v dur=0.2 pan=hook.orange
feel on orange.bounce min=0.2 gap=0.2
  rumble  wave=amBX_thud level=0.12+0.3v dur=0.08 pan=hook.orange
feel on phase.O.introOrbit
  fan     level=0.35 dur=1.0 attack=1.0 release=1.2 pan=none
feel on hook.planet.grab
  rumble  wave=amBX_soft level=0.2 dur=0.2
feel roll orbit.motion min=0.6
  fan     level=0.12+0.15v dur=0.3 pan=touch
feel on orbit.collapse gap=0.4
  rumble  wave=amBX_thud level=0.3 dur=0.12 pan=none
feel on ostrich.step gap=0.2
  rumble  wave=amBX_thud level=0.09+0.16v dur=0.08
feel on orange.ostrich.collision gap=0.3
  rumble  wave=amBX_hit level=0.14+0.26v dur=0.1 pan=hook.orange
