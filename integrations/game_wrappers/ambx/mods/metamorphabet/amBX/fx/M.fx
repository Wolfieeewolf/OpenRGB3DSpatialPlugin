# M: marches on two legs, becomes a monster with eyes and a big mouth; inside are teeth to wobble
# and a tongue. top = eyes, middle = mouth, bottom = steps.
scene M
on set.M
  sweep   dir=up colour=#02419f dur=1.6 width=0.7 level=0.7
# the leg comes up, then lands
roll march.leg.raising
  flash   cells=middle,bottom colour=#02419f dur=0.6 level=0.1+0.3v
on march.step gap=0.15
  spot    from=step size=1 colour=#02419f dur=0.8 level=0.9
on monster.transform
  sweep   dir=up colour=#02419f colour2=#3175e3 dur=1.6 width=0.7 level=0.7
on monster.eye.expand gap=0.2
  spot    size=0.8 cells=top,middle colour=#ffebba dur=1.0 level=0.8
on monster.mouth.open gap=0.4
  ripple  from=middle+n colour=#630532 dur=1.8 speed=2 attack=0.3 level=0.9
  flash   cells=front+top,front+bottom colour=#d1fff3 dur=1.2 attack=0.2 level=0.5
on mouth.intro
  sweep   dir=toward colour=#630532 dur=1.4 width=0.8 level=0.8
on phase.M.mouth
  bed     top=bg mid=#4b0404 bottom=bg level=0.2 fade=1.5
on mouth.tooth.touch gap=0.15
  spot    size=0.8 colour=#d0ffef dur=0.8 level=0.8
roll mouth.tooth.tug
  spot    from=touch size=0.9 colour=#d0ffef dur=0.7 level=0.25+0.5v
on mouth.tooth.collide gap=0.2
  spot    from=touch size=1.1 colour=#b2d9cc dur=0.7 level=0.24+0.45v
roll mouth.tongue.move
  flash   cells=bottom,middle near=1.2 from=touch colour=#4b0404 dur=0.9 level=0.25+0.5v

feel on march.step gap=0.2
  rumble  wave=amBX_thud level=0.35 dur=0.1 pan=step
feel roll monster.move min=0.2
  rumble  wave=amBX_quake level=0.06+0.18v dur=0.2 pan=touch
feel on monster.mouth.open gap=0.5
  rumble  wave=amBX_quake level=0.35 dur=0.5 pan=none
  fan     level=0.4 dur=0.3 attack=0.2 release=0.7 pan=none
feel roll mouth.tooth.tug min=0.15
  rumble  wave=amBX_rattle level=0.08+0.22v dur=0.2 pan=touch
feel on mouth.tooth.collide gap=0.15
  rumble  wave=amBX_hit level=0.09+0.16v dur=0.06
feel roll mouth.tongue.move min=0.2
  rumble  wave=amBX_soft level=0.05+0.18v dur=0.2 pan=touch
