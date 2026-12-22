# Y: a yodel and a yawn, a step back into yesterday, and a yo-yo that pulls at the hand holding it.
scene Y
on set.Y
  sweep   dir=up colour=#ffc657 dur=1.6 width=0.7 level=0.6
on yodel gap=0.5
  sweep   dir=up colour=#ffc657 dur=0.9 width=0.7 level=0.7
  sweep   dir=down colour=#ffc657 dur=1.1 width=0.7 level=0.6 at=0.7
on yawn gap=1
  flash   cells=middle,front colour=#772611 dur=3 attack=1.4 level=0.8
on yesterday.intro
  sweep   dir=rl colour=#ffc657 colour2=#4d9cb0 dur=2 width=0.8 level=0.7
on yesterday.knock gap=0.25
  spot    from=touch size=1.2 colour=#3197b0 dur=0.9 level=0.8
on yesterday.transform
  sweep   dir=rl colour=#4d9cb0 colour2=#3197b0 dur=2 width=0.8 level=0.7
on phase.Y.yoyo
  bed     top=bg mid=bg bottom=#7d28a2 level=0.2 fade=1.5
roll hook.yoyo
  spot    size=0.9 colour=#c400ff dur=0.8 level=0.5+0.4v
roll yoyo.spin
  spinner colours=#c400ff,#7d28a2,#ff37f2,#7d28a2 rps=0.05+0.35v inertia=0.4 hold=0.4 layer=bottom blend=0.8 level=0.2+0.4v

feel on yodel gap=0.5
  rumble  wave=amBX_soft level=0.12 dur=0.25 speed=1.5 pan=none
  rumble  wave=amBX_soft level=0.2 dur=0.25 speed=3 pan=none at=0.35
feel on yawn gap=1
  fan     level=0.35 dur=0.8 attack=1.2 release=1.2 pan=none
feel on yesterday.knock gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.1 pan=touch
feel on yesterday.transform
  fan     level=0.35 dur=0.5 attack=0.4 release=1.0 pan=none
feel roll yoyo.tug min=0.15
  rumble  wave=amBX_soft level=0.08+0.27v dur=0.2 pan=hook.yoyo
feel on yoyo.tick gap=0.25
  rumble  wave=amBX_hit level=0.03+0.07v dur=0.05 pan=hook.yoyo
