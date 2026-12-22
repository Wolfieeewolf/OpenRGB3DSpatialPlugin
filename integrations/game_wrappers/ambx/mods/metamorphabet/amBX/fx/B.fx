# B: a beard grows, a beak opens, bugs swarm out, become a butterfly and back.
# Every bug has its own colour and place. top = bugs, middle = beak, bottom = beard.
scene B
on set.B
  sweep   dir=up colour=#2566e8 dur=1.6 width=0.7 level=0.7
on beard.grow
  sweep   dir=down cells=middle,bottom colour=#2566e8 colour2=#b1face dur=1.6 width=0.7 level=0.8
roll beard.rustle
  flash   cells=bottom,middle near=1 from=touch colour=#b1face dur=0.9 level=0.2+0.55v
on beak.emerge
  sweep   dir=toward cells=middle colour=#fae55f dur=1.0 width=0.7 level=0.8
on beak.open gap=0.3
  spot    from=front+middle size=1.2 colour=#fae55f dur=0.9 level=0.8
roll hook.bug.*
  spot    size=0.55 colour=obj~#69fa73 dur=0.7 level=0.35+0.55v
on phase.B.bugToButterfly
  cycle   colours=#69fa73,#55b2fa,#cdbbfa,#fa9898,#e3e655 cells=top,middle dur=1.6 attack=0.4 blend=1 level=0.6
roll hook.butterfly
  flash   cells=top,middle near=1.3 colour=obj~#cdbbfa dur=0.9 level=0.5+0.4v
on phase.B.butterflyToBugs
  sparkle cells=top,middle count=8 colour=#69fa73 dur=1.8 level=0.6
  sparkle cells=top,middle count=8 colour=#fa9898 dur=1.8 level=0.6
  sparkle cells=top,middle count=8 colour=#e3e655 dur=1.8 level=0.6

feel on beard.grow
  rumble  wave=amBX_soft level=0.15 dur=0.8 speed=1.5
feel roll beard.rustle min=0.2
  rumble  wave=amBX_rattle level=0.08+0.18v dur=0.2 pan=touch
feel on beak.open gap=0.4
  rumble  wave=amBX_thud level=0.25 dur=0.1
feel roll drag.$_B min=0.1
  rumble  wave=amBX_soft level=0.06+0.18v dur=0.2 pan=touch
feel on phase.B.bugToButterfly
  fan     level=0.35 dur=0.3 attack=0.3 release=0.6
feel on butterfly.flap gap=0.6
  fan     level=0.12+0.23v dur=0.1 release=0.4 pan=hook.butterfly
