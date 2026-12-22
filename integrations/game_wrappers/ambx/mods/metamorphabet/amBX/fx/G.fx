# G: a guitar you strum, then a night garden. Pull up a flower and the room fills with its colour,
# from where it stood, and slowly lets it go; ghosts in their own colours drift overhead.
# top = ghosts, middle = flowers / guitar, bottom = stems and grass.
scene G
on set.G
  bed     top=bg mid=#692901 bottom=#692901 level=0.2 fade=1
  sweep   dir=up colour=#692901 dur=1.6 width=0.7 level=0.7
on guitar.transform
  sweep   dir=up colour=#692901 colour2=#f0694a dur=1.8 width=0.7 level=0.7
# six strings: low ones on the left
on guitar.string.0 gap=0.1
  spot    from=left size=0.8 cells=middle,bottom colour=#f0694a dur=1.2 level=0.8
on guitar.string.1 gap=0.1
  spot    from=left,mid size=0.8 cells=middle,bottom colour=#f0694a dur=1.2 level=0.8
on guitar.string.2 gap=0.1
  spot    from=mid size=0.7 cells=middle,bottom colour=#f0694a dur=1.2 level=0.8
on guitar.string.3 gap=0.1
  spot    from=mid size=0.7 cells=middle,top colour=#fcc060 dur=1.2 level=0.8
on guitar.string.4 gap=0.1
  spot    from=mid,right size=0.8 cells=middle,top colour=#fcc060 dur=1.2 level=0.8
on guitar.string.* gap=0.1
  spot    from=right size=0.8 cells=middle,top colour=#fcc060 dur=1.2 level=0.8
on guitar.strum gap=0.3
  sweep   dir=lr cells=middle,bottom colour=#f0694a colour2=#fcc060 dur=1.0 width=0.7 level=0.8
on guitar.bounce gap=0.25
  flash   cells=bottom colour=#692901 dur=0.8 level=0.21+0.39v
on phase.G.garden
  bed     top=black mid=black bottom=#004001 level=0.2 fade=2
on flower.grow gap=0.05
  spot    size=0.6 to=middle nearx=0.6 colour=obj~#606aff dur=1.6 attack=0.4 level=0.7
roll hook.rustle.* min=0.05
  flash   cells=bottom,middle near=0.8 colour=obj~#606aff dur=1.0 level=0.25+0.45v
on flower.pluck.*
  ripple  from=at colour=obj~#ae17e9 dur=3.2 speed=2.2 attack=0.35 level=0.95
  flash   cells=middle,bottom colour=obj~#ae17e9 dur=4 attack=0.9 level=0.7 at=0.2
roll hook.ghost.*
  flash   cells=top nearx=0.8 colour=obj~#ccf1ff dur=1.4 attack=0.5 level=0.45+0.3v

feel on guitar.string.* gap=0.08
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel on guitar.strum gap=0.3
  rumble  wave=amBX_rattle level=0.25 dur=0.3
feel on guitar.bounce
  rumble  wave=amBX_thud level=0.1+0.2v dur=0.1
# the stem holds on, then lets go
feel roll hook.rustle.* min=0.2
  rumble  wave=amBX_rattle level=0.05+0.15v dur=0.2
feel on flower.pluck.*
  rumble  wave=amBX_thud level=0.35 dur=0.12
  fan     level=0.25 dur=0.1 release=0.6
feel roll ghosts.motion min=0.75
  fan     level=0.2 dur=0.3 pan=none
