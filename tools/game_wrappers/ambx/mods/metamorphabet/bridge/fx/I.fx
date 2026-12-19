# I: an iceberg you push, an igloo you open, a ball to bounce, inflate and let go.
# top = sky, middle = iceberg / igloo / ball, bottom = ice floor.
scene I
on set.I
  bed     top=#027fde mid=#cffcf7 bottom=#027fde level=0.12 fade=1
  sweep   dir=up colour=#cffcf7 dur=1.0 width=0.6 level=0.8
on iceberg.transform
  sweep   dir=up colour=#a5e2fa dur=0.9
roll iceberg.move
  flash   cells=bottom colour=#cffcf7 dur=0.3 level=0.15+0.4v
on igloo.appear
  sweep   dir=up colour=#a6f9ff dur=1.0
on igloo.zoom
  sweep   dir=toward colour=#cffcf7 dur=0.8
on phase.I.igloo
  bed     top=#1b60a6 mid=#82e2fa bottom=#397080 level=0.12 fade=1
roll igloo.open
  flash   cells=middle+front colour=#a7faf7 dur=0.3 level=0.2+0.4v
on ball.bounce gap=0.08
  flash   cells=bottom colour=#f5ffd4 dur=0.25 level=0.2+0.6v
on ball.inflate
  sweep   dir=out cells=middle colour=#f5ffd4 dur=0.7
on ball.deflate
  sweep   dir=in cells=middle colour=#f5ffd4 dur=0.6
roll ball.squeak
feel roll iceberg.move min=0.2
  rumble  wave=amBX_road level=0.08+0.22v dur=0.2
feel on ball.bounce min=0.3 gap=0.2
  rumble  wave=amBX_thud level=0.12+0.3v dur=0.08
feel on ball.deflate
  fan     level=0.55 dur=0.35 attack=0.05 release=0.5
