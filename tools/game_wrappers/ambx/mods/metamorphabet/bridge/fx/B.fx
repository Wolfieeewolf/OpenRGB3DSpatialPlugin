# B: a beard grows, a beak opens, bugs swarm out, become a butterfly and back.
# top = butterfly and bugs, middle = beak, bottom = beard.
scene B
on set.B
  bed     top=#200257 mid=#2566e8 bottom=#200257 level=0.14 fade=1
  sweep   dir=up colour=#2566e8 dur=1.0 width=0.6 level=0.8
on beard.grow
  sweep   dir=down cells=middle,bottom colour=#b1face dur=1.3 width=0.6
on phase.B.beard
  bed     top=#200257 mid=#2566e8 bottom=#23414f level=0.13 fade=1
roll beard.rustle
  flash   cells=bottom colour=#b1face dur=0.35 level=0.2+0.6v
on beak.emerge
  sweep   dir=toward cells=middle colour=#fae55f dur=0.6
on beak.open gap=0.2
  flash   cells=middle+front colour=#fae55f dur=0.45 attack=0.02
roll beak.open.rolling
on phase.B.beakAndBug
  bed     top=#293366 mid=#c7bb52 bottom=#200257 level=0.12 fade=1
roll bug.swarm gap=0.15
  sparkle cells=top,middle count=1 colour=#69fa73|#55b2fa|#cdbbfa|#fa9898|#e3e655 dur=0.5 level=0.3+0.5v
  sparkle cells=top count=1 colour=#69fa73|#55b2fa|#cdbbfa|#fa9898|#e3e655 dur=0.5 level=0.3+0.5v
on phase.B.bugToButterfly
  sweep   dir=up colour=#cdbbfa dur=0.9 width=0.6
on phase.B.butterfly
  bed     top=#cdbbfa mid=#2566e8 bottom=#200257 level=0.12 fade=1
on butterfly.flap gap=0.3
  flash   cells=top colour=#cdbbfa dur=0.5 level=0.7
  flash   cells=middle colour=#55b2fa dur=0.4 level=0.3 at=0.05
on phase.B.butterflyToBugs
  sparkle cells=top,middle count=6 colour=#69fa73|#55b2fa|#cdbbfa|#fa9898|#e3e655 dur=0.8
feel roll beard.rustle min=0.2
  rumble  wave=amBX_rattle level=0.12+0.2v dur=0.2
feel on beak.open gap=0.4
  rumble  wave=amBX_thud level=0.3 dur=0.1
feel on grab.$_B
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel roll drag.$_B
  rumble  wave=amBX_rattle level=0.08+0.22v dur=0.2
feel on butterfly.flap gap=0.6
  fan     level=0.35 dur=0.1 release=0.35
