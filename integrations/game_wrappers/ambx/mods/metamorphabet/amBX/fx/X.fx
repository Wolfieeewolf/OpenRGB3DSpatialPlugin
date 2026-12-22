# X: move the x-ray lens and its light goes along; bones light up when touched; then a xylophone:
# each bar in its own colour, low notes on the left, high notes on the right.
scene X
on set.X
  sweep   dir=up colour=#008888 dur=1.6 width=0.7 level=0.7
on xray.intro
  sweep   dir=toward colour=#13adad dur=1.4 width=0.7 level=0.7
roll hook.lens
  spot    size=1 colour=#7dd4ff dur=0.9 level=0.5+0.35v
on xray.dilate gap=0.3
  ripple  from=hook.lens colour=#7dd4ff dur=1.4 speed=2.2 level=0.7
on xray.zoom
  sweep   dir=toward colour=#006c9a dur=1.4 width=0.8 level=0.7
on xray.bone.large.touch
  spot    from=touch size=1.2 colour=#d8eded dur=1.0 level=0.9
on xray.bone.small.* gap=0.1
  spot    from=touch size=0.7 colour=#d8eded dur=0.8 level=0.8
on phase.X.xylophone
  bed     colour=black level=0.05 fade=1.5
on xylophone.hit.* gap=0.04
  flash   nearx=0.6 depth=0.7 colour=obj~#feed64 dur=1.4 attack=0.08 level=0.95

feel roll hook.lens min=0.15
  rumble  wave=amBX_soft level=0.04+0.12v speed=2 dur=0.2
feel on xray.bone.large.touch
  rumble  wave=amBX_thud level=0.28 dur=0.09 pan=touch
feel on xray.bone.small.* gap=0.12
  rumble  wave=amBX_hit level=0.18 dur=0.06 pan=touch
feel on xylophone.hit.* gap=0.06
  rumble  wave=amBX_hit level=0.18 dur=0.05
