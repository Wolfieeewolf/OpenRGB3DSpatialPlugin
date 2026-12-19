# D: a door you knock on opens onto night turning to dawn; drag the sun across the sky; a
# squishy daydream cloud. top = sky and sun, middle = door / cloud, bottom = hills.
scene D
on set.D
  bed     top=#380045 mid=#751672 bottom=#380045 level=0.14 fade=1
  sweep   dir=up colour=#751672 dur=1.0 width=0.6 level=0.8
on door.intro
  sweep   dir=up cells=middle colour=#802a73 dur=0.8
on door.knock gap=0.15
  flash   cells=front+middle colour=#802a73 dur=0.25 attack=0.01
on door.open
  sweep   dir=away colour=#f8029e dur=1.2 width=0.6
roll night
  bed     top=#000767 mid=#12227b bottom=#000000 level=0.13 fade=2
roll dawn
  bed     top=#f8029e mid=#fd6606 bottom=#037007 level=0.16 fade=2
roll sun.move gap=0.1
  flash   cells=top colour=#ffde00 dur=0.3 level=0.25+0.45v
on sun.touch
  ripple  from=top+c colour=#ffde00 dur=0.6 speed=4 level=0.9
on phase.D.day
  bed     top=#02b0fa mid=#fad102 bottom=#037007 level=0.15 fade=1.5
on daydream.transform
  sweep   dir=up colour=#9f7afa dur=0.9
roll daydream.squish
  flash   cells=middle colour=#b896ff dur=0.3 level=0.2+0.5v
roll daydream.move
roll daydream.hold
roll daydream.bg.rolling
on daydream.touch
  ripple  from=middle+c colour=#b896ff dur=0.5 level=0.7
feel on door.knock gap=0.2
  rumble  wave=amBX_thud level=0.45 dur=0.1
feel on door.open
  fan     level=0.45 dur=0.4 release=0.8
feel on sun.touch
  rumble  wave=amBX_hit level=0.12 dur=0.06
feel roll daydream.squish min=0.2
  rumble  wave=amBX_boing level=0.12+0.25v dur=0.2
