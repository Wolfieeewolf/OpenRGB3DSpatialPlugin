# A: the letter shrugs, grows antlers, bends into an arch and ambles on two feet; birds take off.
# top = birds and antler tips, middle = the letter, bottom = feet.
scene A
on set.A
  sweep   dir=up colour=#30c229 dur=1.6 width=0.7 level=0.7
on shrug
  flash   cells=middle,top nearx=1.6 colour=#30c229 dur=0.9 attack=0.2 level=0.6
on antlers.grow
  sweep   dir=up cells=middle,top colour=#30c229 colour2=#f8fac3 dur=2 width=0.6 level=0.8
roll antlers.*
  flash   cells=top,middle nearx=1.1 from=touch colour=#f8fac3 dur=0.8 level=0.3+0.45v
on arch.transform
  ripple  from=c+top colour=#30c229 dur=1.4 speed=2 level=0.7
on amble.footStep gap=0.15
  spot    from=step size=0.9 colour=#30c229 dur=0.8 level=0.28+0.52v
on bird.launch gap=0.3
  sweep   dir=up cells=top,middle colour=#039dfc dur=1.0 width=0.6 level=0.5
# each of the six birds, where it is
roll hook.bird.* min=0.06
  flash   cells=top,middle near=0.7 colour=#039dfc dur=0.8 level=0.3+0.6v

feel on shrug
  rumble  wave=amBX_soft level=0.2 dur=0.2
feel on antlers.grow
  rumble  wave=amBX_soft level=0.18 dur=1.2 speed=1.5
feel roll antlers.* min=0.15
  rumble  wave=amBX_rattle level=0.06+0.16v dur=0.2 pan=touch
feel on amble.footStep gap=0.25
  rumble  wave=amBX_thud level=0.1+0.2v dur=0.1 pan=step
feel on bird.launch gap=0.6
  fan     level=0.5 dur=0.2 release=0.6
