# S: stripy socks to pull and stretch, snakes that slither where they are, and a shadow.
scene S
on set.S
  sweep   dir=up colour=#00f7ff dur=1.6 width=0.7 level=0.7
on sock.intro gap=0.1
  spot    size=1 to=bottom nearx=1 colour=#ffd230|#da7624|#9f4929 dur=1.6 level=0.9
roll sock.tug
  flash   cells=middle,bottom near=1.1 from=touch colour=#ffd230 dur=0.9 level=0.25+0.55v
on phase.S.snake
  sweep   dir=lr cells=bottom,middle colour=#00f7ff dur=1.8 width=0.7 level=0.7
roll hook.snake.*
  flash   cells=bottom,middle near=0.8 colour=#00f7ff dur=0.9 level=0.35+0.5v
on phase.S.shadow
  bed     colour=black level=0.05 fade=3
  sweep   dir=rl colour=#0098e4 dur=2.6 width=0.9 level=0.4

feel on sock.intro gap=0.25
  rumble  wave=amBX_soft level=0.15 dur=0.15
feel roll sock.tug min=0.15
  rumble  wave=amBX_road level=0.08+0.27v speed=0.8+0.8v dur=0.2 pan=touch
feel on release.SockHandler
  rumble  wave=amBX_boing level=0.25 dur=0.2
feel roll hook.snake.* min=0.12
  rumble  wave=amBX_road level=0.06+0.2v speed=0.6 dur=0.2
