# L: a log launches out of a hatch and rolls; the letter lies down and dreams (snoring);
# a lizard walks round a loop. top = dream, middle = the letter, bottom = log / feet.
scene L
on set.L
  bed     top=#003c1f mid=#008c34 bottom=#003c1f level=0.14 fade=1
  sweep   dir=up colour=#008c34 dur=1.0 width=0.6 level=0.8
on log.hatch.swing
  flash   cells=middle+front colour=#9e7929 dur=0.3
on log.launch
  sweep   dir=up colour=#9e7929 dur=0.6 width=0.5
on hatch.shut
  flash   cells=middle colour=#554110 dur=0.25 attack=0.01
on log.bounce gap=0.12
  ripple  from=bottom+c colour=#9e7929 dur=0.4 level=0.4+0.5v
roll log.roll
  chase   dir=lr cells=bottom colour=#9e7929 dur=0.4 rate=1 level=0.25+0.5v
on lazy.relax
  bed     top=#001a0d mid=#003c1f bottom=#001a0d level=0.08 fade=2
roll lazy.snore
  flash   cells=middle colour=#a7bbc4 dur=0.6 attack=0.3 level=0.08+0.25v
roll lazy.dream.bg
on lazy.dream.appear
  sweep   dir=up cells=top colour=#e3f9fe dur=1.2 width=0.7 level=0.7
on lazy.dream.dissolve
  sparkle cells=top count=6 colour=#e3f9fe dur=1.0
on lizard.transform
  bed     top=#003c1f mid=#008c34 bottom=#006528 level=0.14 fade=1
  sweep   dir=lr colour=#008c34 dur=0.8
on lizard.step gap=0.12
  flash   cells=step colour=#00752b dur=0.3 attack=0.01
roll loop.bg
on phase.L.loop
  orbit   layer=middle colour=#e3f9fe dur=2.5 turns=2 tail=0.4 level=0.7
feel on log.launch
  rumble  wave=amBX_thud level=0.4 dur=0.12
feel on hatch.shut
  rumble  wave=amBX_thud level=0.3 dur=0.1
feel on log.bounce gap=0.2
  rumble  wave=amBX_thud level=0.2+0.3v dur=0.1
feel roll log.roll min=0.2
  rumble  wave=amBX_road level=0.12+0.25v dur=0.2
feel roll lazy.snore min=0.5
  rumble  wave=amBX_engine level=0.1 dur=0.2
feel on lizard.step gap=0.25
  rumble  wave=amBX_thud level=0.15 dur=0.06
