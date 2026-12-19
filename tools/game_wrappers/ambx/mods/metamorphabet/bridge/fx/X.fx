# X: an x-ray shows bones, then a xylophone of 13 coloured bars (the game's bar colours,
# low notes left to high notes right). middle/bottom = bars, top = mallets.
scene X
on set.X
  bed     top=#005454 mid=#008888 bottom=#005454 level=0.14 fade=1
  sweep   dir=up colour=#008888 dur=1.0 width=0.6 level=0.8
on xray.intro
  sweep   dir=up colour=#13adad dur=0.8
on xray.dilate
  ripple  from=middle+c colour=#7dd4ff dur=0.6 level=0.8
roll xray.open.rolling
  flash   cells=middle colour=#13adad dur=0.3 level=0.1+0.35v
on xray.move.tick
on xray.zoom
  sweep   dir=toward colour=#7dd4ff dur=0.8
on xray.bone.large.touch
  flash   cells=middle colour=#d8eded dur=0.4 attack=0.01
on xray.bone.small.touch gap=0.1
  flash   cells=middle colour=#d8eded dur=0.25 attack=0.01
on xray.bone.small.*
  flash   cells=rand colour=#d8eded dur=0.25
on phase.X.xylophone
  bed     top=#000000 mid=#003a3a bottom=#000000 level=0.12 fade=1
on xylophone.hit.0
  flash   cells=left+bottom colour=#feed64 dur=0.6 attack=0.01
on xylophone.hit.1
  flash   cells=left+bottom,left+middle colour=#fe8127 dur=0.6 attack=0.01
on xylophone.hit.2
  flash   cells=left+middle colour=#fd4647 dur=0.6 attack=0.01
on xylophone.hit.3
  flash   cells=left+middle,mid+bottom colour=#99aefe dur=0.6 attack=0.01
on xylophone.hit.4
  flash   cells=mid+bottom colour=#57ff63 dur=0.6 attack=0.01
on xylophone.hit.5
  flash   cells=mid+bottom,mid+middle colour=#54fff1 dur=0.6 attack=0.01
on xylophone.hit.6
  flash   cells=mid+middle colour=#49bcff dur=0.6 attack=0.01
on xylophone.hit.7
  flash   cells=mid+middle,right+bottom colour=#feed64 dur=0.6 attack=0.01
on xylophone.hit.8
  flash   cells=right+bottom colour=#fe8127 dur=0.6 attack=0.01
on xylophone.hit.9
  flash   cells=right+bottom,right+middle colour=#fd4647 dur=0.6 attack=0.01
on xylophone.hit.10
  flash   cells=right+middle colour=#99aefe dur=0.6 attack=0.01
on xylophone.hit.11
  flash   cells=right+middle,right+top colour=#57ff63 dur=0.6 attack=0.01
on xylophone.hit.12
  flash   cells=right+top colour=#54fff1 dur=0.6 attack=0.01
feel on xray.bone.*.touch gap=0.2
  rumble  wave=amBX_hit level=0.18 dur=0.06
feel on xylophone.hit.* gap=0.08
  rumble  wave=amBX_hit level=0.15 dur=0.05
