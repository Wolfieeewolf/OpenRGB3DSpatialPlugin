# R: knock, and the first knock is a clap of thunder; rain falls drop by drop; a robot walks on
# two legs you can feel. top = clouds, middle = robot, bottom = puddles and feet.
scene R
on set.R
  sweep   dir=up colour=#c35233 dur=1.6 width=0.7 level=0.7
# lightning as one soft bloom from above, no flicker: the thunder is in the rumble
on letter.knock.thunderclap
  sweep   dir=down colour=#63ecff dur=1.6 width=1.0 level=0.8
on letter.knock gap=0.25
  spot    size=1.2 colour=#c35233 dur=0.8 level=0.8
on phase.R.introRain
  bed     top=#00c2ff mid=bg bottom=#00c2ff level=0.18 fade=2
roll rain.rolling gap=0.2
  sparkle cells=top count=2 colour=#00c2ff|#63ecff dur=1.0 level=0.2+0.4v
on rain.hit.ground gap=0.04
  flash   cells=bottom nearx=0.45 colour=#00c2ff dur=0.6 level=0.6
on rain.hit.robot gap=0.06
  spot    size=0.5 colour=#63ecff dur=0.5 level=0.5
on robot.intro
  sweep   dir=up colour=#e5603c dur=1.6 width=0.7 level=0.8
roll hook.leg.*
  flash   cells=bottom,middle nearx=0.8 colour=#e5603c dur=0.7 level=0.2+0.5v
on robot.step gap=0.12
  flash   cells=bottom nearx=0.9 colour=#c35233 dur=0.8 level=0.32+0.59v
# every step also counts as a small collision in the game: only the real ones
on robot.collision min=0.26 gap=0.25
  spot    size=1.3 colour=#e5603c dur=0.8 level=0.32+0.59v

feel on letter.knock.thunderclap
  rumble  wave=amBX_thunder level=0.6 dur=1.2 pan=none
  fan     level=0.45 dur=0.2 release=0.8 pan=none
feel on letter.knock gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.1
feel on phase.R.introRain
  fan     level=0.25 dur=0.6 attack=0.8 release=1.2 pan=none
feel roll hook.leg.* min=0.15
  rumble  wave=amBX_engine level=0.06+0.2v dur=0.2
feel on robot.step gap=0.15
  rumble  wave=amBX_thud level=0.14+0.26v dur=0.1
feel on robot.collision min=0.26 gap=0.3
  rumble  wave=amBX_crash level=0.14+0.26v dur=0.12
