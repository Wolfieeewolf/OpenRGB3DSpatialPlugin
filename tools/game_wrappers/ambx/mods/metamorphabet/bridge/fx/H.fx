# H: a hand puppet; each finger becomes an animal that calls when touched.
# top = hen, middle = the hand, bottom = horse gallop / hog.
scene H
on set.H
  bed     top=#014d25 mid=#018a18 bottom=#014d25 level=0.14 fade=1
  sweep   dir=up colour=#018a18 dur=1.0 width=0.6 level=0.8
on hand.transform
  sweep   dir=up colour=#3db839 dur=0.9
on finger.transform gap=0.3
  sparkle cells=middle,top count=3 colour=#3db839 dur=0.5
roll hand.move
  flash   cells=middle colour=#3db839 dur=0.3 level=0.1+0.3v
on hound gap=0.3
  flash   cells=front+middle colour=#3db839 dur=0.25 attack=0.01
  flash   cells=front+middle colour=#3db839 dur=0.25 attack=0.01 at=0.3
on horse gap=0.5
  chase   dir=lr cells=bottom colour=#3db839 dur=0.9 rate=3 width=0.4
on hen gap=0.3
  sparkle cells=top count=4 colour=#fcfcfc dur=0.5
on hog gap=0.3
  flash   cells=bottom colour=#026911 dur=0.4
  flash   cells=bottom colour=#3db839 dur=0.3 at=0.2
on hare gap=0.3
  sweep   dir=up colour=#3db839 dur=0.35 width=0.5
feel on hound gap=0.3
  rumble  wave=amBX_thud level=0.3 dur=0.08
feel on horse gap=0.5
  rumble  wave=amBX_road level=0.3 dur=0.6
feel on hog gap=0.3
  rumble  wave=amBX_rattle level=0.25 dur=0.3
feel on hare gap=0.3
  rumble  wave=amBX_thud level=0.2 dur=0.08
