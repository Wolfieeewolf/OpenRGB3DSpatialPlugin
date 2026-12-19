# Y: mouths yodel and yawn, the letter becomes yesterday's (knock knock), a yo-yo spins on a
# string you tug. top = yodel, middle = yo-yo, bottom = pebbles.
scene Y
on set.Y
  bed     top=#5d2400 mid=#ffc657 bottom=#5d2400 level=0.13 fade=1
  sweep   dir=up colour=#ffc657 dur=1.0 width=0.6 level=0.8
on yodel gap=0.3
  sweep   dir=up colour=#ffc657 dur=0.5 width=0.5
  sweep   dir=down colour=#ffc657 dur=0.5 width=0.5 at=0.5
on yawn gap=0.5
  flash   cells=middle colour=#772611 dur=1.6 attack=0.6 level=0.6
on yesterday.intro
  bed     top=#004251 mid=#4d9cb0 bottom=#307d8b level=0.13 fade=1.5
on yesterday.transform
  sweep   dir=rl colour=#3197b0 dur=1.0
  bed     top=#002d51 mid=#3197b0 bottom=#00558b level=0.13 fade=1.5
on yesterday.knock gap=0.2
  flash   cells=middle colour=#3197b0 dur=0.25 attack=0.01
on phase.Y.yoyo
  bed     top=#5d2400 mid=#7d28a2 bottom=#5d2400 level=0.13 fade=1
roll yoyo.spin
  spinner colours=#c400ff,#ff37f2,#7d28a2 rps=0.4+2v inertia=0.4 hold=0.4 layer=middle blend=0.4
on yoyo.tick
roll yoyo.tug
  sweep   dir=down cells=middle colour=#fefefe dur=0.3 level=0.2+0.4v
feel on yawn gap=1
  fan     level=0.3 dur=0.6 attack=0.5 release=0.8
feel on yesterday.knock gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.1
feel roll yoyo.tug min=0.2
  rumble  wave=amBX_road level=0.12+0.25v dur=0.2
