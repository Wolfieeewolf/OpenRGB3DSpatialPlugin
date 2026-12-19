# G: a guitar you strum, then a night garden: flowers grow from the floor, pluck them and the
# room takes that flower's colour (from the game) before fading; ghosts drift above.
# top = ghosts, middle = flowers / guitar, bottom = stems and grass.
scene G
on set.G
  bed     top=#36120a mid=#692901 bottom=#36120a level=0.14 fade=1
  sweep   dir=up colour=#692901 dur=1.0 width=0.6 level=0.8
on guitar.transform
  sweep   dir=up colour=#f0694a dur=0.9
on guitar.string.0
  flash   cells=left+middle,left+bottom colour=#f0694a dur=0.6 attack=0.01
on guitar.string.1
  flash   cells=left+middle,mid+bottom colour=#f0694a dur=0.6 attack=0.01
on guitar.string.2
  flash   cells=mid+middle colour=#f0694a dur=0.6 attack=0.01
on guitar.string.3
  flash   cells=mid+middle,mid+bottom colour=#fcc060 dur=0.6 attack=0.01
on guitar.string.4
  flash   cells=right+middle,mid+bottom colour=#fcc060 dur=0.6 attack=0.01
on guitar.string.5
  flash   cells=right+middle,right+bottom colour=#fcc060 dur=0.6 attack=0.01
on guitar.strum gap=0.15
  sweep   dir=lr cells=middle,bottom colour=#fcc060 dur=0.45 width=0.5
on guitar.bounce
  ripple  from=bottom+c colour=#f0694a dur=0.45 level=0.8
on phase.G.garden
  bed     top=#10181c mid=#082008 bottom=#004001 level=0.12 fade=1.5
on flower.grow gap=0.1
  sparkle cells=bottom count=2 colour=#0066ec|#606aff|#705dff|#8c4eff|#ae17e9|#e9b70f|#b91e5f|#007d81 dur=0.8
roll flower.grow.rolling
roll flower.rustle
  flash   cells=bottom colour=#0066ec|#606aff|#8c4eff|#ae17e9|#e9b70f|#b91e5f dur=0.4 level=0.15+0.35v
on flower.pluck.left
  flash   cells=left+middle,left+bottom colour=obj~#ae17e9 dur=0.35 attack=0.01
  flash   cells=middle,bottom colour=obj~#ae17e9 dur=2.2 attack=0.15 level=0.75 at=0.1
on flower.pluck.right
  flash   cells=right+middle,right+bottom colour=obj~#ae17e9 dur=0.35 attack=0.01
  flash   cells=middle,bottom colour=obj~#ae17e9 dur=2.2 attack=0.15 level=0.75 at=0.1
roll ghosts.motion
  orbit   layer=top colour=#ccf1ff|#b8ffdf|#a3f4ff|#daffd1 dur=0.9 turns=0.5 tail=0.55 level=0.25+0.5v
feel on guitar.string.*
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel on guitar.strum gap=0.3
  rumble  wave=amBX_rattle level=0.3 dur=0.25
feel on guitar.bounce
  rumble  wave=amBX_thud level=0.3 dur=0.1
feel on flower.pluck.*
  rumble  wave=amBX_hit level=0.3 dur=0.08
feel roll ghosts.motion min=0.75
  fan     level=0.2 dur=0.3
