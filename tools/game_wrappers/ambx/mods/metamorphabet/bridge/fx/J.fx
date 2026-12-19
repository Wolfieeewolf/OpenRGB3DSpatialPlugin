# J: a wobbly letter jiggles, arms juggle glowing balls, a jellyfish pulses in deep water.
# top = jellyfish / thrown balls, middle = the letter, bottom = deep water.
scene J
on set.J
  bed     top=#280d40 mid=#734bb8 bottom=#280d40 level=0.14 fade=1
  sweep   dir=up colour=#734bb8 dur=1.0 width=0.6 level=0.8
on jiggle.snap gap=0.15
  flash   cells=middle colour=#734bb8 dur=0.35 attack=0.01
roll jiggle.vibrate
  strobe  cells=middle colour=#734bb8 dur=0.2 rate=12 level=0.2+0.4v
on juggle.transform
  sweep   dir=up colour=#7651b8 dur=0.8
on juggle.toss gap=0.1
  sweep   dir=up cells=middle,top colour=#61ffd7|#ff6666|#4ba6fa dur=0.5 width=0.5
on juggle.catch gap=0.1
  flash   cells=middle colour=#61ffd7|#ff6666|#4ba6fa dur=0.3 attack=0.01
on phase.J.jellyfishIntro
  bed     top=#4ba6fa mid=#280d40 bottom=#140924 level=0.12 fade=1.5
on jellyfish.splashes
  ripple  from=top+c colour=#91defa dur=0.7 level=0.8
on jellyfish.transform
  sweep   dir=up colour=#91defa dur=0.9 width=0.6
roll jellyfish.bg
on jellyfish.pulse gap=0.3
  ripple  from=top+c colour=#91defa dur=0.9 speed=2.5 level=0.75
feel on jiggle.snap gap=0.25
  rumble  wave=amBX_boing level=0.35 dur=0.2
feel roll jiggle.vibrate min=0.2
  rumble  wave=amBX_rattle level=0.12+0.25v dur=0.2
feel on juggle.catch gap=0.2
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel on jellyfish.pulse gap=0.6
  fan     level=0.3 dur=0.15 release=0.5
feel on jellyfish.splashes
  fan     level=0.4 dur=0.2 release=0.5
