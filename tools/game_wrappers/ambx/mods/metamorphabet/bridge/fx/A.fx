# A: the letter shrugs, grows antlers, bends into an arch, ambles on two feet, birds take off.
# top = birds and antler tips, middle = the letter, bottom = feet.
scene A
on set.A
  bed     top=#024000 mid=#30c229 bottom=#024000 level=0.14 fade=1
  sweep   dir=up colour=#30c229 dur=1.0 width=0.6 level=0.8
on shrug
  sweep   dir=up cells=middle,top colour=#30c229 dur=0.4 level=0.6
on antlers.grow
  sweep   dir=up colour=#f8fac3 dur=1.6 width=0.5 level=0.8
on phase.A.antlers
  bed     top=#f8fac3 mid=#30c229 bottom=#024000 level=0.12 fade=1.5
roll antlers.up
  flash   cells=top colour=#f8fac3 dur=0.3 level=0.25+0.5v
roll antlers.down
  flash   cells=top colour=#f8fac3 dur=0.3 level=0.25+0.5v
on arch.transform
  sweep   dir=lr cells=middle,top colour=#30c229 dur=1.0 width=0.6
on amble.footStep gap=0.15
  flash   cells=step colour=#30c229 dur=0.35 attack=0.01
on bird.launch gap=0.3
  sweep   dir=up colour=#39dffc dur=0.7 width=0.5
on bird.flap.individual gap=0.12
  sparkle cells=top count=2 colour=#39dffc|#f8fac3 dur=0.4 level=0.8
roll bird.flap.continuous
  orbit   layer=top colour=#39dffc dur=0.7 turns=0.6 tail=0.5 level=0.3+0.5v
roll bird.flap.singleChannel
feel on grab.Antlers
  rumble  wave=amBX_thud level=0.25 dur=0.1
feel on amble.footStep gap=0.25
  rumble  wave=amBX_thud level=0.3 dur=0.1
feel on bird.launch gap=0.6
  fan     level=0.55 dur=0.2 release=0.5
