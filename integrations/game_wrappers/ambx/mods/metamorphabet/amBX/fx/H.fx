# H: a hand you can pull about; its fingers turn into a hound, a horse, a hen, a hog and a hare,
# each with its own light and rhythm at its own finger.
scene H
on set.H
  sweep   dir=up colour=#018a18 dur=1.6 width=0.7 level=0.7
on hand.transform
  sweep   dir=up colour=#018a18 colour2=#3db839 dur=1.6 width=0.7 level=0.7
on finger.transform gap=0.25
  spot    from=touch size=0.9 colour=#3db839 dur=1.2 level=0.8
roll hand.move
  flash   cells=middle,bottom near=1.2 from=touch colour=#018a18 dur=0.8 level=0.15+0.4v
on hole.open
  sweep   dir=in cells=middle colour=#024d1b dur=1.2 width=0.7 level=0.7
on hole.close
  sweep   dir=out cells=middle colour=#018a18 dur=1.0 width=0.7 level=0.6
on hound gap=0.4
  spot    size=1.1 colour=#3db839 dur=0.9 level=0.9
on horse gap=0.6
  spot    size=1 to=bottom nearx=1 colour=#3db839 dur=1.6 level=0.8
on hen gap=0.4
  spot    size=0.7 colour=#fcfcfc dur=1.0 level=0.7
  sparkle cells=top count=5 colour=#fcfcfc dur=1.6 level=0.5 at=0.15
on hog gap=0.4
  flash   cells=middle,bottom nearx=1 colour=#026911 dur=1.4 attack=0.25 level=0.9
on hare gap=0.4
  spot    size=0.9 to=top nearx=0.9 colour=#3db839 dur=1.0 level=0.9

feel on hand.transform
  rumble  wave=amBX_soft level=0.18 dur=0.8 speed=1.5 pan=none
feel roll hand.move min=0.2
  rumble  wave=amBX_soft level=0.05+0.15v dur=0.2 pan=touch
feel on finger.transform gap=0.25
  rumble  wave=amBX_boing level=0.2 dur=0.2
# woof-woof, clip-clop, snort, hop
feel on hound gap=0.4
  rumble  wave=amBX_thud level=0.35 dur=0.09 repeat=2 every=0.28
feel on horse gap=0.6
  rumble  wave=amBX_hit level=0.28 dur=0.05 repeat=3 every=0.36
  rumble  wave=amBX_hit level=0.18 dur=0.05 at=0.13 repeat=3 every=0.36
feel on hen gap=0.4
  rumble  wave=amBX_hit level=0.1 dur=0.05 repeat=3 every=0.14
feel on hog gap=0.4
  rumble  wave=amBX_rattle level=0.3 dur=0.45 speed=2
  fan     level=0.2 dur=0.1 release=0.4
feel on hare gap=0.4
  rumble  wave=amBX_thud level=0.22 dur=0.07 repeat=2 every=0.22
