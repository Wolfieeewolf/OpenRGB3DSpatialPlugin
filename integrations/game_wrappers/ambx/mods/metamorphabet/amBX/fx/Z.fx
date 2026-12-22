# Z: zippers, each in its own colour under your finger; a zebra in black and white; zoom into its
# eye and out into space with flying children. top = space and children, middle = Z and zebra.
scene Z
on set.Z
  sweep   dir=up colour=#38d0c6 dur=1.6 width=0.7 level=0.7
on zipper.appear gap=0.1
  flash   cells=top,middle,bottom nearx=0.8 colour=obj~#00e1e8 dur=1.4 level=0.8
on zipper.tug.tick gap=0.06
  flash   near=0.9 from=touch depth=0.7 colour=obj~#fcff46 dur=1.0 level=0.85
on zebra.transform
  sweep   dir=lr colour=#fefefe dur=1.6 width=0.45 level=0.7
  sweep   dir=lr colour=#000000 dur=1.6 width=0.45 at=0.5
  sweep   dir=lr colour=#fefefe dur=1.6 width=0.45 level=0.7 at=1.0
on phase.Z.zebra
  bed     top=bg mid=#fefefe bottom=bg level=0.15 fade=1.5
roll zebra.move
  flash   cells=middle,top near=1.2 from=touch colour=#fefefe dur=0.9 level=0.15+0.4v
on zebra.awaken
  flash   cells=front+middle,front+top colour=#fefefe dur=1.4 attack=0.4 level=0.7
on zebra.teeth.clack gap=0.25
  flash   cells=front+middle colour=#fefefe dur=0.6 level=0.6
on zoom.intro.eye
  sweep   dir=toward colour=#fefefe dur=1.6 width=0.8 level=0.6
on zoom.eye.open
  ripple  from=middle+n colour=#cc32fb dur=2 speed=1.8 attack=0.3 level=0.8
roll zoom.zooming
  chase   dir=away colour=#cc32fb dur=1.6 rate=0.7 width=0.9 level=0.15+0.45v
on zoom.intro.space
  bed     top=#19034c mid=#19034c bottom=black level=0.2 fade=2.5
  sparkle cells=top,middle count=16 colour=#00aaff dur=5 level=0.7
roll zoom.space.bg gap=1.5
  sparkle cells=top,middle count=2 colour=#00aaff|#fefefe dur=2.4 level=0.4
roll hook.kid.*
  spot    size=0.6 colour=#3df3ff dur=0.8 level=0.35+0.5v
on zoom.kid.touch gap=0.15
  spot    from=touch size=1.2 colour=#3df3ff dur=1.0 level=0.8
on theEnd.intro
  spin    colours=#0073df,#00ac76,#b1006a,#bfa900,#009fc7,#aa00c8 dur=10 turns=1 ease=both blend=0.8 level=0.8

feel on zipper.tug.tick gap=0.07
  rumble  wave=amBX_hit level=0.15 dur=0.05 pan=touch
feel roll zebra.move min=0.25
  rumble  wave=amBX_soft level=0.05+0.12v dur=0.2 pan=touch
feel on zebra.awaken
  fan     level=0.3 dur=0.2 release=0.6 pan=none
feel on zebra.teeth.clack gap=0.2
  rumble  wave=amBX_hit level=0.3 dur=0.06 pan=none
feel roll zoom.zooming min=0.15
  fan     level=0.15+0.5v dur=0.3 pan=none
feel on zoom.intro.space
  rumble  wave=amBX_soft level=0.3 dur=0.8 speed=0.6 pan=none
  fan     level=0.45 dur=0.4 release=1.2 pan=none
# a child swoops past your side
feel roll hook.kid.* min=0.4
  fan     level=0.1+0.25v dur=0.2
feel on zoom.kid.touch gap=0.2
  rumble  wave=amBX_boing level=0.2 dur=0.15 pan=touch
feel on theEnd.intro
  fan     level=0.3 dur=1.5 attack=1.0 release=1.5 pan=none
