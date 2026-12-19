# T: a tree grows; telescope, tambourine, tassels with bells and a stretchy tongue sprout from
# it; a table whose dishes slide and smash. top = telescope / bells, middle = tree / table,
# bottom = dishes breaking.
scene T
on set.T
  bed     top=#012842 mid=#0370a6 bottom=#012842 level=0.14 fade=1
  sweep   dir=up colour=#0370a6 dur=1.0 width=0.6 level=0.8
on tree.grow
  sweep   dir=up colour=#03608f dur=2.0 width=0.6
on telescope.intro
  flash   cells=top colour=#c2e8ff dur=0.6
roll telescope.spin
  orbit   layer=top colour=#18d9ff dur=0.6 turns=0.6 tail=0.4 level=0.3+0.5v
on tambourine.intro
  sparkle cells=top count=4 colour=#a5deff dur=0.6
on tambourine.jingle gap=0.08
  sparkle cells=top,middle count=2 colour=#c4c4c4|#a5deff dur=0.35 level=0.8
on tassels.intro
  sweep   dir=down cells=top colour=#ded283 dur=0.6
on tassels.bell gap=0.08
  sparkle cells=top count=1 colour=#ded283 dur=0.4
roll tongue.stretch
  flash   cells=front+middle colour=#1487c1 dur=0.3 level=0.2+0.5v
on tongue.release
  ripple  from=middle+n colour=#18d9ff dur=0.5 level=0.8
on table.intro
  sweep   dir=lr cells=middle colour=#2a96d5 dur=0.8
roll table.dishes.slide
  chase   dir=lr cells=middle colour=#b2e4ff dur=0.4 rate=1 level=0.2+0.4v
on table.dish.break gap=0.12
  flash   cells=middle,bottom colour=#ffffff dur=0.12 attack=0.01
  sparkle cells=bottom count=3 colour=#b2e4ff dur=0.5 at=0.05
feel on tambourine.jingle gap=0.2
  rumble  wave=amBX_rattle level=0.2 dur=0.12
# the tambourine's own vibration after a hit (v = 1 at the hit, easing out over 1.5 s)
feel roll hook.tambourine min=0.05
  rumble  wave=amBX_rattle level=0.08+0.4v dur=0.3
feel roll tongue.stretch min=0.2
  rumble  wave=amBX_boing level=0.08+0.2v dur=0.2
feel on tongue.release
  rumble  wave=amBX_boing level=0.35 dur=0.2
feel roll table.dishes.slide min=0.2
  rumble  wave=amBX_road level=0.08+0.2v dur=0.2
feel on table.dish.break gap=0.2
  rumble  wave=amBX_crash level=0.45 dur=0.2
