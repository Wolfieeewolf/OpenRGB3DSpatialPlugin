# O: an orange bounces, squashes and rolls; planets orbit a sun (they fall in when let go);
# an ostrich strides into the orange. top = space, middle = planets, bottom = ground.
scene O
on set.O
  bed     top=#5e0000 mid=#df9c07 bottom=#5e0000 level=0.14 fade=1
  sweep   dir=up colour=#df9c07 dur=1.0 width=0.6 level=0.8
on orange.emerge
  sweep   dir=up colour=#c43b00 dur=0.8
on orange.bounce gap=0.1
  ripple  from=bottom+c colour=#ff7a1a dur=0.4 level=0.4+0.5v
roll orange.squash
  flash   cells=middle,bottom colour=#c43b00 dur=0.3 level=0.2+0.5v
roll orange.roll
  chase   dir=lr cells=bottom colour=#c43b00 dur=0.4 rate=1 level=0.25+0.5v
on orbit.intro
  sweep   dir=out cells=middle colour=#ffcf24 dur=1.0
on phase.O.orbit
  bed     top=#05020c mid=#3a1800 bottom=#05020c level=0.12 fade=1.5
roll orbit.motion
  orbit   layer=middle colour=#0086d1|#c43500|#00ad20|#922fd5|#d47c06|#4086ff|#ac0e68 dur=0.7 turns=0.5 tail=0.35 level=0.3+0.5v
roll orbit.motion.overlay
on orbit.collapse gap=0.15
  flash   cells=core colour=#ffcf24 dur=0.25 level=0.6
on phase.O.ostrich
  bed     top=#5e0000 mid=#a64e16 bottom=#4e0078 level=0.14 fade=1
on ostrich.step gap=0.15
  flash   cells=step colour=#fe980a dur=0.3 attack=0.01
on orange.ostrich.collision gap=0.3
  flash   cells=middle,bottom colour=#ff7a1a dur=0.35 attack=0.01
feel on orange.bounce min=0.2 gap=0.2
  rumble  wave=amBX_thud level=0.15+0.3v dur=0.08
feel roll orange.squash min=0.2
  rumble  wave=amBX_boing level=0.12+0.25v dur=0.2
feel roll orange.roll min=0.2
  rumble  wave=amBX_road level=0.08+0.2v dur=0.2
feel on ostrich.step gap=0.25
  rumble  wave=amBX_thud level=0.25 dur=0.08
feel on orange.ostrich.collision gap=0.4
  rumble  wave=amBX_hit level=0.4 dur=0.1
