# L: a log is launched and rolls after your finger; the letter falls asleep and breathes; a lizard
# walks; a loop. top = the dream, middle = the letter, bottom = the log and feet.
scene L
on set.L
  sweep   dir=up colour=#008c34 dur=1.6 width=0.7 level=0.7
on log.hatch.*
  flash   cells=middle+front colour=#20bb42 dur=0.8 level=0.6
on log.launch
  sweep   dir=toward cells=middle,bottom colour=#9e7929 dur=1.0 width=0.7 level=0.9
roll hook.log
  flash   cells=bottom,middle nearx=1 colour=#9e7929 dur=0.8 level=0.35+0.5v
on log.bounce gap=0.25
  flash   cells=bottom nearx=1.4 from=hook.log colour=#9e7929 dur=0.8 level=0.3+0.5v
on lazy.relax
  bed     colour=bg level=0.1 fade=3
roll hook.breath
  flash   cells=middle,bottom colour=#008c34 dur=1.5 attack=0.6 level=0.05+0.35v
on lazy.dream.appear
  sweep   dir=up cells=top,middle colour=#e3f9fe dur=2.4 width=0.9 level=0.6
on lazy.dream.dissolve
  sparkle cells=top count=8 colour=#e3f9fe dur=2 level=0.5
on lizard.transform
  bed     colour=bg level=0.2 fade=1.5
  sweep   dir=lr colour=#20bb42 dur=1.4 width=0.7 level=0.7
on lizard.step gap=0.15
  spot    from=step size=0.8 colour=#00752b dur=0.7 level=0.24+0.45v
on phase.L.loop
  orbit   colour=#e3f9fe dur=5 turns=2.5 climb=1 tail=0.6 level=0.8

feel on log.launch
  rumble  wave=amBX_shot level=0.4 dur=0.12
  fan     level=0.35 dur=0.15 release=0.5
feel on log.hatch.*
  rumble  wave=amBX_thud level=0.22 dur=0.1
feel on log.bounce gap=0.2
  rumble  wave=amBX_thud level=0.15+0.3v dur=0.1 pan=hook.log
feel roll hook.log min=0.08
  rumble  wave=amBX_road level=0.1+0.35v dur=0.2
# asleep: a low snore, and a little air with every breath out
feel roll lazy.snore min=0.5
  rumble  wave=amBX_soft level=0.1 dur=0.2 speed=0.7 pan=none
feel roll hook.breath min=0.5
  fan     level=0.05+0.15v dur=0.3 pan=none
feel on lizard.step gap=0.2
  rumble  wave=amBX_hit level=0.05+0.09v dur=0.06 pan=step
feel on phase.L.loop
  fan     level=0.4 dur=1.0 attack=0.6 release=1.2 pan=none
