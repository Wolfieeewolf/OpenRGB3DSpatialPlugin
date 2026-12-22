# D: a door you knock on opens onto the night; drag the sun and the sky goes through dawn and
# morning to day; a squishy daydream cloud. The room's sky is the game's sky.
# top = sky and sun, middle = door / cloud, bottom = hills.
scene D
on set.D
  sweep   dir=up colour=#751672 dur=1.6 width=0.7 level=0.7
on door.intro
  sweep   dir=up cells=middle,bottom colour=#802a73 dur=1.2 width=0.7 level=0.7
on door.knock gap=0.2
  spot    from=touch size=1.1 colour=#802a73 dur=0.7 level=0.8
on phase.D.openDoor
  sweep   dir=away colour=#12227b dur=P width=0.9 level=0.7
on phase.D.dawn
  bed     top=bg mid=bg bottom=#037007 level=0.3 fade=2
roll hook.sun
  flash   cells=top,middle near=1.2 colour=obj~#fad102 dur=1.2 level=0.65+0.3v
on sun.touch
  ripple  from=hook.sun colour=hook.sun~#ffde00 dur=1.2 speed=2.5 level=0.7
on phase.D.day
  bed     top=bg mid=bg bottom=#037007 level=0.35 fade=1.5
on daydream.transform
  sweep   dir=out cells=middle,top colour=#fcfcfc colour2=#9f7afa dur=1.6 width=0.8 level=0.7
roll hook.cloud.* min=0.05
  flash   cells=top,middle near=1.1 colour=#fcfcfc dur=1.0 level=0.2+0.55v
on daydream.touch
  spot    size=1.2 colour=#fcfcfc dur=1.0 level=0.6

feel on door.knock gap=0.2
  rumble  wave=amBX_thud level=0.4 dur=0.1 pan=touch
feel on phase.D.openDoor
  fan     level=0.4 dur=0.6 attack=0.8 release=1.2 pan=none
  rumble  wave=amBX_road level=0.12 dur=0.8 speed=0.6 pan=none
feel on sun.touch
  rumble  wave=amBX_soft level=0.12 dur=0.15 pan=hook.sun
feel roll hook.sun min=0.15
  rumble  wave=amBX_soft level=0.04+0.14v dur=0.2
feel roll hook.cloud.* min=0.12
  rumble  wave=amBX_boing level=0.08+0.2v dur=0.2
  fan     level=0.08+0.22v dur=0.2
