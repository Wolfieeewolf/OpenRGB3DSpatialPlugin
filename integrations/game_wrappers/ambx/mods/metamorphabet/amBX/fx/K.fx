# K: a kettle that boils and whistles, a knight with coloured feathers to pull and a visor to slam,
# a kaleidoscope the room turns with. top = steam and feathers, middle = body, bottom = heat, feet.
scene K
on set.K
  sweep   dir=up colour=#b83d3b dur=1.6 width=0.7 level=0.7
on kettle.transform
  sweep   dir=up colour=#b83d3b colour2=#a12727 dur=1.4 width=0.7 level=0.7
roll kettle.boil
  flash   cells=bottom,middle colour=#a12727 dur=1.0 level=0.15+0.5v
roll kettle.whistle
  flash   cells=top colour=white dur=1.2 attack=0.4 level=0.1+0.5v
on kettle.lid.bounce gap=0.25
  flash   cells=top nearx=1 from=c colour=#b03c3c dur=0.6 level=0.21+0.39v
on knight.transform
  sweep   dir=up colour=#8f1b1b dur=1.4 width=0.7 level=0.7
on knight.step gap=0.2
  spot    from=step size=1 colour=#ab2729 dur=0.8 level=0.8
roll knight.visor.move
  flash   cells=front+middle,front+top colour=#ad2d2f dur=0.7 level=0.15+0.4v
on knight.visor.hit min=0.12 gap=0.25
  flash   cells=front+middle,front+top colour=#fcfcfc colour2=#ad2d2f dur=0.9 attack=0.08 level=0.28+0.52v
# the feather you hold: its own colour, out from its tip
on hook.feather
  flash   cells=top,middle near=1.4 from=touch colour=obj~#34e9fa dur=1.6 attack=0.2 level=0.9
on knight.feather.withdraw gap=0.15
  sweep   dir=down cells=top,middle colour=obj~#34e9fa dur=1.2 width=0.7 level=0.7
roll knight.crest.rustle
  flash   cells=top nearx=1 from=touch colour=#ad282a dur=0.8 level=0.15+0.4v
on kaleidoscope.transform
  spin    colours=#00baff,#b452ff,#00ffc9,#ebff00,#eb5c00,#de00c1 dur=2.7 turns=0.7 ease=up blend=0.8 level=0.7
on phase.K.kaleidoscope
  bed     top=#0236d4 mid=#6100c9 bottom=#de00c1 level=0.22 fade=2
roll kaleidoscope.spin
  spinner colours=#00baff,#b452ff,#00ffc9,#ebff00,#eb5c00,#de00c1 rps=0.05+0.3v inertia=0.6 hold=0.6 blend=0.8 level=0.35+0.5v

feel roll kettle.boil min=0.25
  rumble  wave=amBX_rattle level=0.04+0.16v dur=0.2 pan=none
feel roll kettle.whistle min=0.25
  fan     level=0.2+0.45v dur=0.3 pan=none
feel on kettle.lid.bounce gap=0.2
  rumble  wave=amBX_hit level=0.07+0.13v dur=0.06
feel on knight.step gap=0.25
  rumble  wave=amBX_thud level=0.4 dur=0.12 pan=step
feel roll knight.visor.move min=0.2
  rumble  wave=amBX_rattle level=0.05+0.12v dur=0.2
feel on knight.visor.hit min=0.12 gap=0.25
  rumble  wave=amBX_crash level=0.14+0.26v dur=0.15
feel on hook.feather
  rumble  wave=amBX_hit level=0.12 dur=0.06 pan=touch
feel on knight.feather.withdraw gap=0.2
  rumble  wave=amBX_thud level=0.2 dur=0.08
  fan     level=0.2 dur=0.08 release=0.4
feel roll kaleidoscope.clatter.* min=0.25
  rumble  wave=amBX_rattle level=0.05+0.15v dur=0.2 pan=none
