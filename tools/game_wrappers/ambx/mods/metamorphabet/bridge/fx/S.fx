# S: socks you tug, snakes slithering along the floor, a shadow.
# top = sky, middle = socks, bottom = snakes.
scene S
on set.S
  bed     top=#0098e4 mid=#00f7ff bottom=#00304a level=0.12 fade=1
  sweep   dir=up colour=#00f7ff dur=1.0 width=0.6 level=0.8
on sock.intro gap=0.3
  sweep   dir=down cells=middle,bottom colour=#ffd230|#da7624|#9f4929 dur=0.8
roll sock.tug
  flash   cells=middle colour=#ffd230 dur=0.3 level=0.2+0.5v
on phase.S.snake
  bed     top=#0098e4 mid=#004a6e bottom=#00f7ff level=0.12 fade=1
roll snake.motion
  chase   dir=lr cells=bottom colour=#00f7ff dur=0.4 rate=0.8 width=0.4 level=0.25+0.5v
on snake.move.tick
on phase.S.shadow
  bed     top=#001a28 mid=#002838 bottom=#000000 level=0.08 fade=1.5
  sweep   dir=rl colour=#003a50 dur=1.5 width=0.7 level=0.6
feel roll sock.tug min=0.2
  rumble  wave=amBX_road level=0.1+0.25v dur=0.2
feel roll drag.MultiSnakeHandler min=0.2
  rumble  wave=amBX_road level=0.08+0.2v dur=0.2
