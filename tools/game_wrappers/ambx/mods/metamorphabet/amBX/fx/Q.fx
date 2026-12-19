# Q: ducks waddle and quack, the ground trembles into a quake, then a quilt whose patches you
# pull off and that fall back. top = quack, middle = quilt, bottom = feet / tremble.
scene Q
on set.Q
  bed     top=#245d00 mid=#ffde00 bottom=#245d00 level=0.13 fade=1
  sweep   dir=up colour=#ffde00 dur=1.0 width=0.6 level=0.8
on duck.footstep gap=0.12
  flash   cells=step colour=#ffcf00 dur=0.25 attack=0.01 level=0.7
on duck.quack gap=0.15
  flash   cells=front+middle colour=#faff00|#17c0fe dur=0.3 attack=0.01
on quack.big
  flash   cells=front colour=#faff00 dur=0.5 attack=0.01
  ripple  from=middle+n colour=#faff00 dur=0.6 level=0.6
on phase.Q.quakeBuildup
  bed     top=#123000 mid=#245d00 bottom=#3a2a00 level=0.12 fade=1
roll quake.tremble
  flash   cells=bottom colour=#ffde00 dur=0.25 level=0.15+0.45v
on quake.bounce gap=0.12
  flash   cells=bottom colour=#ffde00 dur=0.2 level=0.5
on quake.burst
  flash   cells=all colour=#fff0c0 dur=0.25 attack=0.01
  ripple  from=bottom+c colour=#ffde00 dur=0.8 speed=3 level=0.8 at=0.1
on phase.Q.quilt
  bed     top=#1e7d55 mid=#3e7f00 bottom=#245d00 level=0.13 fade=1
on quilt.intro
  sweep   dir=up colour=#00c1ff|#ffa400|#d470ff|#ffe500|#7bff00|#ff6565 dur=0.9
on quilt.bounce min=0.35 gap=0.08
  flash   cells=rand colour=#00c1ff|#ffa400|#d470ff|#00ffed|#ffe500|#7bff00|#7e5eff|#ff6565|#ff8a00|#f06bff|#e1ff00|#00f0ff|#00ff9c|#ff7ba2 dur=0.3 level=0.3+0.5v
on quilt.bounce
on quilt.snap gap=0.1
  flash   cells=middle colour=#00c1ff|#ffa400|#d470ff|#00ffed|#ffe500|#7bff00|#ff6565|#f06bff dur=0.35 attack=0.01
on quilt.pickup
  sweep   dir=up cells=middle,top colour=#ffe500|#00c1ff|#f06bff dur=0.5
on quilt.complete
  cycle   colours=#00c1ff,#ffa400,#d470ff,#00ffed,#ffe500,#7bff00,#7e5eff,#ff6565 dur=2.5 loops=1 blend=0.5
feel on quack.big
  rumble  wave=amBX_boing level=0.35 dur=0.25
# the game's own quake shake (v = how hard the letter is shaking this moment)
feel roll hook.quake min=0.05
  rumble  wave=amBX_quake level=0.1+0.6v dur=0.3
feel on quake.burst
  rumble  wave=amBX_explosion level=0.7 dur=0.6
  fan     level=0.6 dur=0.3 release=0.8
feel on grab.Duck
  rumble  wave=amBX_hit level=0.12 dur=0.06
feel on quilt.snap gap=0.2
  rumble  wave=amBX_hit level=0.3 dur=0.08
feel on quilt.pickup gap=0.3
  rumble  wave=amBX_thud level=0.2 dur=0.08
feel on quilt.complete
  fan     level=0.4 dur=0.5 release=0.8
