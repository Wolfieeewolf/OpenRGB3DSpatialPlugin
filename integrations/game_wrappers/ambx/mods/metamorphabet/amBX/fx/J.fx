# J: jiggle it like jelly, juggle three balls, each in its own colour, and it swims off as a
# jellyfish. top = high balls, middle = arms, bottom = the deep.
scene J
on set.J
  sweep   dir=up colour=#734bb8 dur=1.6 width=0.7 level=0.7
roll jiggle.vibrate
  flash   cells=middle,top near=1.4 from=touch colour=#734bb8 dur=1.0 level=0.25+0.5v
on jiggle.snap gap=0.25
  ripple  from=at colour=#734bb8 dur=1.0 speed=3 level=0.28+0.52v
on juggle.transform
  sweep   dir=up colour=#734bb8 colour2=#7651b8 dur=1.4 width=0.7 level=0.7
roll hook.jball.*
  spot    size=0.65 colour=obj~#61ffd7 dur=0.6 level=0.5+0.4v
on phase.J.jellyfishIntro
  bed     top=#280d40 mid=#140924 bottom=black level=0.2 fade=2
on jellyfish.splashes
  ripple  from=c+top colour=#91defa dur=1.6 speed=2.5 level=0.8
roll hook.jelly
  spot    size=1.2 colour=#734bb8 dur=1.0 level=0.45+0.35v
on jellyfish.pulse gap=0.4
  ripple  from=hook.jelly colour=#91defa dur=1.8 speed=1.8 attack=0.3 level=0.7

feel roll jiggle.vibrate min=0.15
  rumble  wave=amBX_boing level=0.08+0.25v dur=0.2 pan=touch
feel on jiggle.snap gap=0.25
  rumble  wave=amBX_boing level=0.12+0.23v dur=0.25
feel on juggle.toss gap=0.2
  fan     level=0.18 dur=0.08 release=0.3
feel on juggle.catch gap=0.15
  rumble  wave=amBX_thud level=0.2 dur=0.07
feel on jellyfish.splashes
  fan     level=0.4 dur=0.2 release=0.6 pan=none
  rumble  wave=amBX_soft level=0.3 dur=0.4 pan=none
feel on jellyfish.pulse gap=0.6
  fan     level=0.28 dur=0.15 attack=0.2 release=0.7 pan=hook.jelly
