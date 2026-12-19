# M: the letter marches, fattens into a monster (eyes pop, mouth roars), then a mouth whose
# teeth you pull. top = monster eyes, middle = mouth / teeth (front), bottom = marching feet.
scene M
on set.M
  bed     top=#029adb mid=#02419f bottom=#082449 level=0.13 fade=1
  sweep   dir=up colour=#02419f dur=1.0 width=0.6 level=0.8
roll march.leg.raising
  flash   cells=bottom colour=#02419f dur=0.3 level=0.1+0.3v
on march.step gap=0.15
  flash   cells=step colour=#029adb dur=0.35 attack=0.01
on monster.transform
  sweep   dir=up colour=#124494 dur=0.9
on phase.M.monster
  bed     top=#1a193d mid=#02419f bottom=#082449 level=0.13 fade=1
on monster.eye.expand gap=0.2
  flash   cells=top+front colour=#ffebba dur=0.4
on monster.mouth.open gap=0.3
  flash   cells=middle+front colour=#630532 dur=0.6 attack=0.05
  ripple  from=middle+n colour=#d1fff3 dur=0.5 level=0.5
roll monster.move
on mouth.intro
  sweep   dir=toward colour=#1a60bd dur=0.8
on phase.M.mouth
  bed     top=#1a60bd mid=#330303 bottom=#1a60bd level=0.13 fade=1
on mouth.tooth.touch
  flash   cells=front+middle colour=#d0ffef dur=0.3
roll mouth.tooth.tug
  flash   cells=front+middle colour=#d0ffef dur=0.3 level=0.15+0.4v
on mouth.tooth.collide gap=0.1
  flash   cells=front colour=#d0ffef dur=0.15 attack=0.01 level=0.55
feel on march.step gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.1
feel on grab.MonsterHandler
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel on monster.mouth.open gap=0.5
  rumble  wave=amBX_quake level=0.35 dur=0.4
  fan     level=0.35 dur=0.3 release=0.5
feel roll mouth.tooth.tug min=0.2
  rumble  wave=amBX_rattle level=0.1+0.25v dur=0.2
feel on mouth.tooth.collide gap=0.15
  rumble  wave=amBX_hit level=0.22 dur=0.06
