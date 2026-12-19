# N: a block of neighbours' windows that open and light up, a nose that inflates and blows,
# a neck that stretches and creaks. top = top windows, middle = windows / nose, bottom = street.
scene N
on set.N
  bed     top=#201b43 mid=#4133b0 bottom=#201b43 level=0.14 fade=1
  sweep   dir=up colour=#4133b0 dur=1.0 width=0.6 level=0.8
on neighbor.open gap=0.1
  flash   cells=rand colour=#ffc8b6|#dbd18a|#ebafd2|#ffe9a0 dur=0.9 attack=0.05
on neighbor.open.top gap=0.1
  flash   cells=top colour=#ffe9a0 dur=0.9 attack=0.05 level=0.8
on neighbor.touch
  flash   cells=middle colour=#ffc8b6|#dbd18a|#d6983b|#ebafd2|#bf97cd dur=0.3
on neighbor.release
  ripple  from=middle+c colour=#4133b0 dur=0.4 level=0.5
on nose.intro
  sweep   dir=toward cells=middle colour=#ffc8b6 dur=0.7
on nose.inflate
  sweep   dir=out cells=middle colour=#ffc8b6 dur=0.6
on nose.deflate
  sweep   dir=away colour=#ffc8b6 dur=0.6
on neck.intro
  sweep   dir=up colour=#4133b0 dur=1.0
on neck.tie.expand
  flash   cells=middle+front colour=#e63939 dur=0.5
roll neck.creak
  flash   cells=middle colour=#4133b0 dur=0.3 level=0.15+0.35v
roll neck.kids
on neck.tie.touch
  flash   cells=middle+front colour=#e63939 dur=0.35
feel on neighbor.touch
  rumble  wave=amBX_hit level=0.15 dur=0.06
feel on nose.deflate
  fan     level=0.5 dur=0.3 attack=0.05 release=0.5
# the nose pushing the neck while it inflates / deflates
feel roll hook.jolt min=0.3
  rumble  wave=amBX_boing level=0.08+0.2v dur=0.3
feel roll neck.creak min=0.3
  rumble  wave=amBX_rattle level=0.08+0.18v dur=0.2
