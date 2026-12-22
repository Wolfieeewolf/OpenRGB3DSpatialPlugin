# I: an iceberg you can bob about, an igloo that opens, and children with a ball: hold it and it
# fills (a rumble that grows with it), let go and the air rushes out (wind from where it is).
# top = sky, middle = ice and ball, bottom = sea.
scene I
on set.I
  sweep   dir=up colour=#cffcf7 dur=1.6 width=0.7 level=0.6
on iceberg.transform
  sweep   dir=up colour=#cffcf7 colour2=#a5e2fa dur=1.8 width=0.7 level=0.7
roll iceberg.move
  flash   cells=middle,bottom near=1.3 from=touch colour=#a5e2fa dur=1.0 level=0.2+0.5v
on igloo.appear
  sweep   dir=up cells=bottom,middle colour=#a6f9ff dur=1.6 width=0.7 level=0.7
on igloo.zoom
  sweep   dir=toward colour=#a6f9ff dur=1.4 width=0.8 level=0.7
on phase.I.igloo
  bed     top=#1b60a6 mid=#82e2fa bottom=#397080 level=0.2 fade=1.5
roll igloo.open
  flash   cells=middle,top colour=#a7faf7 dur=1.0 level=0.15+0.45v
roll hook.ball
  spot    size=0.8 colour=#f5ffd4 dur=0.9 level=0.4+0.4v
# as big as the ball is full
roll hook.inflate
  spot    size=0.7+1.2v colour=#f5ffd4 dur=1.0 level=0.45+0.5v
roll hook.deflate
  spot    size=0.7+1.2v colour=#f5ffd4 colour2=#38c3ff dur=0.8 level=0.3+0.5v
on ball.bounce min=0.2 gap=0.2
  spot    from=hook.ball size=1.1 colour=#7bdf9a|#bcb9ff|#60e9d4|#38c3ff|#ffa3a3 dur=0.8 level=0.2+0.6v
on kids.turn gap=0.4
  sparkle cells=bottom,middle count=4 colour=#7bdf9a|#bcb9ff|#ffa3a3 dur=1.2 level=0.5

feel roll iceberg.move min=0.15
  rumble  wave=amBX_quake level=0.08+0.22v dur=0.2 pan=touch
feel on igloo.appear
  rumble  wave=amBX_soft level=0.2 dur=0.6 pan=none
feel roll hook.inflate
  rumble  wave=amBX_soft level=0.08+0.3v speed=0.6+1.4v dur=0.2
feel roll hook.deflate min=0.05
  fan     level=0.2+0.6v dur=0.2
feel on ball.bounce min=0.25 gap=0.2
  rumble  wave=amBX_boing level=0.1+0.25v dur=0.12 pan=hook.ball
