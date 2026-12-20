# U: underpants roll and bounce, an upset face cries (tears splash), an umbrella opens over it,
# then everything floats upwards. top = umbrella / clouds, middle = face, bottom = tears.
scene U
on set.U
  bed     top=#31194e mid=#74519f bottom=#31194e level=0.14 fade=1
  sweep   dir=up colour=#74519f dur=1.0 width=0.6 level=0.8
on underwear.intro
  sweep   dir=up cells=bottom,middle colour=#f7edcf dur=0.8
roll underwear.roll
  chase   dir=lr cells=bottom colour=#f7edcf dur=0.4 rate=1 level=0.2+0.4v
on underwear.bounce gap=0.15
  ripple  from=bottom+c colour=#f7edcf dur=0.4 level=0.7
on face.intro
  sweep   dir=toward cells=middle colour=#604087 dur=0.7
on phase.U.upset
  bed     top=#1a1030 mid=#4b2e6f bottom=#1a1030 level=0.11 fade=1
on upset.teardrop.splash gap=0.08
  sparkle cells=bottom count=1 colour=#00f0ff dur=0.3 level=0.6
on face.eye.left gap=0.2
  flash   cells=left+middle+front colour=#00f0ff dur=0.3
on face.mouth.sad gap=0.3
  flash   cells=middle colour=#4b2e6f dur=0.6
on face.mouth.happy
  sweep   dir=up colour=#0fb363 dur=0.7
on face.ear.nose gap=0.2
  flash   cells=middle colour=#cb5034 dur=0.3
on umbrella.intro
  sweep   dir=out cells=top colour=#7d51b3 dur=0.8
roll umbrella.open
  flash   cells=top colour=#895eb8 dur=0.3 level=0.2+0.5v
roll umbrella.close
  flash   cells=top colour=#754da2 dur=0.3 level=0.15+0.4v
on phase.U.upwards
  bed     top=#a9a6cb mid=#74519f bottom=#31194e level=0.13 fade=1.5
  sweep   dir=up colour=#a9a6cb dur=2.0 width=0.7 level=0.7
roll upwards.bg
feel on underwear.bounce gap=0.25
  rumble  wave=amBX_thud level=0.25 dur=0.08
feel roll umbrella.open min=0.3
  fan     level=0.2+0.35v dur=0.25
feel on phase.U.upwards
  fan     level=0.4 dur=1.0 attack=0.6 release=1.2
