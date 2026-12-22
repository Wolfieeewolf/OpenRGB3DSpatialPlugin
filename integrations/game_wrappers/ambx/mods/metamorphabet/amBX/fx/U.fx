# U: underpants roll by; a face you can upset (tears) or cheer up; pump the umbrella and every
# stroke is a puff of air, until it lifts you up through the clouds.
scene U
on set.U
  sweep   dir=up colour=#74519f dur=1.6 width=0.7 level=0.7
on underwear.intro
  sweep   dir=up cells=bottom,middle colour=#f7edcf dur=1.4 width=0.7 level=0.7
roll underwear.roll
  chase   dir=lr cells=bottom colour=#f7edcf dur=1.0 rate=0.7 width=0.8 level=0.2+0.4v
on underwear.bounce gap=0.25
  ripple  from=c+bottom colour=#f7edcf dur=0.9 speed=3 level=0.24+0.45v
on face.intro
  sweep   dir=toward cells=middle colour=#74519f dur=1.2 width=0.7 level=0.7
on face.eye.* gap=0.2
  spot    from=touch size=0.8 colour=#32b8fe dur=1.0 level=0.8
on face.mouth.sad gap=0.4
  sweep   dir=down colour=#32b8fe dur=1.6 width=0.8 level=0.5
on face.mouth.happy
  sweep   dir=up colour=#0fb363 dur=1.4 width=0.8 level=0.8
on face.ear.nose gap=0.2
  spot    from=touch size=0.9 colour=#0fb363 dur=0.9 level=0.7
on phase.U.upset
  bed     top=bg mid=bg bottom=#00f0ff level=0.15 fade=2
on upset.teardrop.splash gap=0.05
  flash   cells=bottom nearx=0.5 colour=#00f0ff dur=0.8 level=0.24+0.45v
on umbrella.intro
  sweep   dir=out cells=top,middle colour=#7d51b3 dur=1.4 width=0.7 level=0.8
roll umbrella.open
  flash   cells=top colour=#7d51b3 dur=0.8 level=0.25+0.6v
roll umbrella.close
  flash   cells=middle colour=#7d51b3 dur=0.8 level=0.2+0.4v
on phase.U.upwards
  bed     top=#a9a6cb mid=bg bottom=bg level=0.25 fade=2
  sweep   dir=down colour=#a9a6cb dur=3 width=0.9 level=0.6
on upwards.cloud.poof* gap=0.2
  spot    size=1.2 colour=#a9a6cb dur=1.6 attack=0.25 level=0.24+0.45v

feel roll underwear.roll min=0.2
  rumble  wave=amBX_road level=0.05+0.15v dur=0.2
feel on underwear.bounce gap=0.25
  rumble  wave=amBX_boing level=0.09+0.16v dur=0.12
feel on face.eye.* gap=0.3
  rumble  wave=amBX_hit level=0.12 dur=0.06 pan=touch
feel on face.mouth.sad gap=0.4
  rumble  wave=amBX_soft level=0.2 dur=0.5 speed=0.6 pan=none
feel roll umbrella.open min=0.2
  fan     level=0.15+0.45v dur=0.2 pan=none
feel on umbrella.close.start gap=0.4
  rumble  wave=amBX_soft level=0.15 dur=0.12 pan=none
feel on phase.U.upwards
  fan     level=0.45 dur=1.5 attack=0.8 release=1.5 pan=none
  rumble  wave=amBX_soft level=0.25 dur=0.5 pan=none
feel on upwards.cloud.poof* gap=0.4
  fan     level=0.1+0.2v dur=0.15 release=0.7
