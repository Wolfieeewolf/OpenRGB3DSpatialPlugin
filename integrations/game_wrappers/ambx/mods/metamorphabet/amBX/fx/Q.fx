# Q: ducks quack and patter about, the ground quakes and bursts, then a quilt to sew together,
# every patch in its own colour where you put it.
scene Q
on set.Q
  sweep   dir=up colour=#ffde00 dur=1.6 width=0.7 level=0.6
on duck.footstep gap=0.1
  flash   cells=bottom nearx=0.6 colour=obj~#faff00 dur=0.6 level=0.17+0.33v
on duck.quack gap=0.1
  spot    size=0.9 colour=obj~#faff00 dur=0.8 level=0.85
on quack.big
  ripple  from=middle+n colour=#ffde00 dur=1.4 speed=2.5 level=0.85
on phase.Q.quakeBuildup
  bed     top=bg mid=bg bottom=#ffde00 level=0.15 fade=1.5
roll hook.quake
  flash   cells=bottom,middle colour=#ffde00 dur=0.9 attack=0.3 level=0.1+0.5v
on quake.burst
  ripple  from=c+bottom colour=#ffde00 colour2=#ff8a00 dur=2 speed=5 attack=0.15 level=1
on phase.Q.quilt
  bed     colour=bg level=0.2 fade=1.5
on quilt.intro
  spin    colours=#00c1ff,#ffa400,#d470ff,#ffe500,#7bff00,#ff6565 dur=2.4 turns=0.4 ease=both blend=0.6 level=0.6
on quilt.pickup
  spot    size=1 to=middle nearx=1 colour=obj~#ffe500 dur=1.4 level=0.9
on quilt.bounce min=0.2 gap=0.06
  spot    size=0.7 colour=obj~#00ffed dur=0.8 level=0.25+0.5v
on quilt.snap gap=0.1
  ripple  from=at colour=obj~#d470ff dur=1.4 speed=2.5 level=0.9
on quilt.complete
  spin    colours=#00c1ff,#ffa400,#d470ff,#00ffed,#ffe500,#7bff00,#7e5eff,#ff6565 dur=6 turns=1 ease=both blend=0.6 level=0.9

feel on duck.quack gap=0.2
  rumble  wave=amBX_hit level=0.14 dur=0.06
feel on quack.big
  rumble  wave=amBX_boing level=0.35 dur=0.25
  fan     level=0.25 dur=0.1 release=0.5
feel roll hook.quake min=0.05
  rumble  wave=amBX_quake level=0.1+0.55v dur=0.3 pan=none
feel on quake.burst
  rumble  wave=amBX_explosion level=0.7 dur=0.6 pan=none
  fan     level=0.6 dur=0.3 release=1.0 pan=none
feel on quilt.pickup gap=0.2
  rumble  wave=amBX_soft level=0.18 dur=0.1
feel on quilt.snap gap=0.15
  rumble  wave=amBX_hit level=0.3 dur=0.08
feel on quilt.complete
  fan     level=0.4 dur=0.6 attack=0.4 release=1.2 pan=none
