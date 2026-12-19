# K: a kettle boils and whistles, a knight clanks and drops plume feathers, a kaleidoscope turns.
# top = steam / plume, middle = kettle / knight / kaleidoscope, bottom = heat and steps.
scene K
on set.K
  bed     top=#3b1212 mid=#b83d3b bottom=#3b1212 level=0.14 fade=1
  sweep   dir=up colour=#b83d3b dur=1.0 width=0.6 level=0.8
on kettle.transform
  sweep   dir=up colour=#8f2222 dur=0.8
roll kettle.boil
  flash   cells=bottom colour=#ff6a2a dur=0.3 level=0.15+0.45v
roll kettle.whistle
  flash   cells=top colour=#ffffff dur=0.3 level=0.15+0.5v
on kettle.lid.bounce gap=0.1
  flash   cells=top+mid colour=#a12727 dur=0.25 attack=0.01
on knight.transform
  sweep   dir=up colour=#8f1b1b dur=0.9
on knight.step gap=0.2
  ripple  from=bottom+c colour=#ab2729 dur=0.4 level=0.8
on knight.visor.hit gap=0.15
  flash   cells=front+middle colour=#ffffff dur=0.18 attack=0.01
  flash   cells=front+middle colour=#ad2d2f dur=0.4 at=0.1 level=0.7
roll knight.visor.move
on knight.feather.withdraw gap=0.2
  sparkle cells=top count=3 colour=#34e9fa|#02cc10|#ed34fa|#fad234|#fa3434|#fa9a2d|#3491fa dur=0.6
roll knight.crest.rustle gap=0.15
  sparkle cells=top count=1 colour=#34e9fa|#ed34fa|#fad234|#3491fa dur=0.4
on kaleidoscope.transform
  sweep   dir=out colour=#fad234 dur=0.8
roll kaleidoscope.spin
  spinner colours=#34e9fa,#02cc10,#ed34fa,#fad234,#fa3434,#fa9a2d,#3491fa rps=0.2+1.5v inertia=0.5 hold=0.4 blend=0.4
roll kaleidoscope.bg
roll kaleidoscope.clatter.a
roll kaleidoscope.clatter.b
on kaleidoscope.tick
feel roll kettle.boil min=0.3
  rumble  wave=amBX_rattle level=0.06+0.18v dur=0.2
feel roll kettle.whistle min=0.3
  fan     level=0.25+0.45v dur=0.3
feel on kettle.lid.bounce gap=0.2
  rumble  wave=amBX_hit level=0.2 dur=0.06
feel on knight.step gap=0.3
  rumble  wave=amBX_thud level=0.4 dur=0.12
feel on knight.visor.hit gap=0.25
  rumble  wave=amBX_hit level=0.4 dur=0.1
feel roll kaleidoscope.clatter.a min=0.3
  rumble  wave=amBX_rattle level=0.06+0.15v dur=0.2
