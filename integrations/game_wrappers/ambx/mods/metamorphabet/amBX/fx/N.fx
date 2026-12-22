# N: neighbours at their windows, each where they are and in the colour they wear; a nose that
# fills (rumble) and sneezes the air out (wind); a neck with a bow tie that creaks from side to side.
scene N
on set.N
  sweep   dir=up colour=#4133b0 dur=1.6 width=0.7 level=0.7
on neighbor.open* gap=0.05
  spot    size=0.7 colour=obj~#ffc8b6 dur=1.6 attack=0.25 level=0.85
on neighbor.touch gap=0.1
  spot    size=0.8 colour=obj~#ffc8b6 dur=1.0 level=0.8
on neighbor.release
  spot    size=1.2 colour=obj~#4133b0 dur=1.0 level=0.5
on nose.intro
  sweep   dir=toward cells=middle colour=#ffb0c2 dur=1.2 width=0.7 level=0.8
roll hook.inflate
  spot    size=0.8+1.1v colour=#ffb0c2 dur=1.0 level=0.4+0.5v
roll hook.deflate
  spot    size=0.8+1.1v colour=#ffb0c2 dur=0.8 level=0.3+0.5v
on nose.deflate
  sweep   dir=away colour=#ffb0c2 dur=1.3 width=0.8 level=0.6
on neck.intro
  sweep   dir=up colour=#4133b0 dur=2 width=0.7 level=0.7
on neck.tie.expand
  sweep   dir=out cells=middle,front colour=#d798fe dur=1.2 width=0.7 level=0.8
roll hook.neck min=0.05
  spot    size=1 colour=#d798fe dur=0.9 level=0.25+0.5v
on neck.tie.touch gap=0.2
  spot    size=1 colour=#d798fe dur=1.0 level=0.9
on neck.kids.scream gap=0.5
  sparkle cells=top,middle count=6 colour=#8ca3ff|#dac400|#b5a9df dur=1.4 level=0.6

feel on neighbor.open* gap=0.2
  rumble  wave=amBX_hit level=0.12 dur=0.05
feel on neighbor.touch
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel roll hook.inflate
  rumble  wave=amBX_soft level=0.08+0.3v speed=0.6+1.4v dur=0.2 pan=none
feel roll hook.deflate
  fan     level=0.2+0.55v dur=0.25 pan=none
feel roll hook.neck min=0.2
  rumble  wave=amBX_rattle level=0.06+0.18v dur=0.2
feel roll hook.jolt min=0.3
  rumble  wave=amBX_boing level=0.08+0.2v dur=0.3 pan=none
feel on neck.tie.touch
  rumble  wave=amBX_boing level=0.25 dur=0.2
