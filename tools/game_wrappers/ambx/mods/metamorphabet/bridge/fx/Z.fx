# Z: zippers you pull open in rainbow colours, a zebra waking (ear, teeth), then zooming into
# its eye and out into space with a swarm of kids, and THE END.
# top = space / kids, middle = zipper / zebra, bottom = ground.
scene Z
on set.Z
  bed     top=#004c03 mid=#38d0c6 bottom=#004c03 level=0.13 fade=1
  sweep   dir=up colour=#38d0c6 dur=1.0 width=0.6 level=0.8
on zipper.appear gap=0.3
  sweep   dir=down cells=middle colour=#00e1e8|#fcff46|#51ff45|#ff4a4a|#47b7fe|#5d7bff|#ff7818|#ff63dd dur=0.6
on zipper.tug.tick gap=0.06
  flash   cells=middle+rand colour=#00e1e8|#fcff46|#51ff45|#ff4a4a|#47b7fe|#5d7bff|#ff7818|#ff63dd dur=0.25 attack=0.01
roll zipper.tug
on zebra.transform
  sweep   dir=lr colour=#fefefe dur=0.4 width=0.3
  sweep   dir=lr colour=#303030 dur=0.4 width=0.3 at=0.2
  sweep   dir=lr colour=#fefefe dur=0.4 width=0.3 at=0.4
on phase.Z.zebra
  bed     top=#004c03 mid=#7a7a7a bottom=#004c03 level=0.12 fade=1
roll zebra.move
on zebra.awaken
  flash   cells=front+middle colour=#fefefe dur=0.5
on zebra.teeth.clack gap=0.12
  flash   cells=front+middle colour=#fefefe dur=0.15 attack=0.01
on zoom.intro.eye
  sweep   dir=toward colour=#fefefe dur=0.8
on zoom.eye.open
  ripple  from=middle+n colour=#38d0c6 dur=0.7 level=0.8
on zoom.eye.spin.tick.*
roll zoom.eye.open.rolling
roll zoom.eye.bg
roll zoom.zooming
  chase   dir=away colour=#ffffff dur=0.4 rate=2 width=0.3 level=0.15+0.4v
on zoom.intro.space
  bed     top=#000010 mid=#000018 bottom=#000000 level=0.12 fade=1.5
  sparkle cells=top count=8 colour=#ffffff dur=1.2
roll zoom.space.bg gap=0.4
  sparkle cells=top count=1 colour=#ffffff|#c8d8ff dur=0.8 level=0.6
roll zoom.kid.swoop
  orbit   layer=top colour=#ff63dd|#47b7fe|#fcff46|#51ff45 dur=0.6 turns=0.6 tail=0.4 level=0.25+0.5v
on zoom.kid.yell gap=0.2
  flash   cells=top colour=#fcff46|#ff63dd|#47b7fe dur=0.3
on zoom.kid.touch
  flash   cells=top colour=#ffffff dur=0.25
on theEnd.intro
  cycle   colours=#d56f62,#e2d43a,#1eb488,#6393f4,#eb9536,#a697fc dur=6 loops=1 blend=0.5 level=0.7
feel on zipper.tug.tick gap=0.1
  rumble  wave=amBX_rattle level=0.15 dur=0.06
feel on zebra.teeth.clack gap=0.2
  rumble  wave=amBX_hit level=0.3 dur=0.06
feel roll zoom.zooming min=0.2
  fan     level=0.2+0.5v dur=0.3
feel on zoom.intro.space
  fan     level=0.45 dur=0.4 release=1.0
feel on theEnd.intro
  fan     level=0.3 dur=1.5 attack=1.0 release=2.0
