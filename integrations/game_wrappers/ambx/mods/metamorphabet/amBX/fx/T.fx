# T: a tree grows and hangs out its toys: a telescope, a tambourine, tassels with bells, a tongue
# and a laid table. Each lights where it hangs. top = telescope and bells, middle = tree.
scene T
on set.T
  sweep   dir=up colour=#0370a6 dur=1.6 width=0.7 level=0.7
on tree.grow
  sweep   dir=up colour=#0370a6 colour2=#18d9ff dur=3 width=0.7 level=0.7
on tassels.intro
  spot    size=0.9 colour=#ded283 dur=1.4 level=0.8
on telescope.intro
  spot    size=0.9 colour=#18d9ff dur=1.4 level=0.8
on tambourine.intro
  spot    size=0.9 colour=#a5deff dur=1.4 level=0.8
on t*.intro
  spot    size=1 colour=#2a96d5 dur=1.4 level=0.8
roll telescope.spin
  orbit   layer=top colour=#18d9ff dur=1.2 turns=0.8 tail=0.6 level=0.3+0.5v
on tambourine.jingle gap=0.12
  spot    size=1 colour=#a5deff dur=1.0 level=0.28+0.52v
  sparkle cells=top count=3 colour=#c4c4c4 dur=1.2 level=0.17+0.33v
on tassels.bell gap=0.1
  flash   cells=top,middle near=0.7 colour=#ded283 dur=1.0 level=0.8
roll tongue.stretch
  spot    from=touch size=1 colour=#1487c1 dur=0.8 level=0.25+0.5v
on tongue.release
  ripple  from=at colour=#1487c1 dur=1.2 speed=3 level=0.28+0.52v
roll table.dishes.slide
  flash   cells=middle near=1.2 from=touch colour=#b2e4ff dur=0.8 level=0.2+0.45v
on table.dish.break gap=0.15
  sweep   dir=down cells=middle,bottom colour=#b2e4ff dur=0.9 width=0.7 level=0.7
  sparkle cells=bottom count=4 colour=#ac537a|#c37506|#7b53b5 dur=1.4 level=0.7 at=0.2

feel on tree.grow
  rumble  wave=amBX_quake level=0.2 dur=1.5 pan=none
feel roll telescope.spin min=0.2
  rumble  wave=amBX_rattle level=0.04+0.12v dur=0.2 pan=touch
# the tambourine's own shake: 1 at the hit, dying away
feel roll hook.tambourine min=0.05
  rumble  wave=amBX_rattle level=0.05+0.35v speed=2 dur=0.2
feel on tassels.bell gap=0.2
  rumble  wave=amBX_hit level=0.08 dur=0.05
feel roll tongue.stretch min=0.15
  rumble  wave=amBX_soft level=0.05+0.22v speed=0.6+1.2v dur=0.2 pan=touch
feel on tongue.release
  rumble  wave=amBX_boing level=0.12+0.23v dur=0.25
feel roll table.dishes.slide min=0.2
  rumble  wave=amBX_road level=0.06+0.18v dur=0.2 pan=touch
feel on table.dish.break gap=0.2
  rumble  wave=amBX_crash level=0.4 dur=0.2
