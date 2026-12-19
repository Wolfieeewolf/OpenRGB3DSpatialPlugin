# R: a knock and a thunderclap bring rain; a robot runs through it, legs swinging and bumping.
# top = clouds / lightning / rain, middle = robot, bottom = splashes and steps.
scene R
on set.R
  bed     top=#4f1414 mid=#c35233 bottom=#4f1414 level=0.14 fade=1
  sweep   dir=up colour=#c35233 dur=1.0 width=0.6 level=0.8
on letter.knock.thunderclap
  flash   cells=top colour=#ffffff dur=0.15 attack=0.01
  flash   cells=top colour=#c8d8ff dur=0.7 at=0.18 level=0.6
  sweep   dir=down colour=#c8d8ff dur=0.5 at=0.2 level=0.5
on letter.knock gap=0.2
  flash   cells=middle colour=#c35233 dur=0.25 attack=0.01
on phase.R.introRain
  bed     top=#10202c mid=#4f1414 bottom=#002a3a level=0.13 fade=1
roll rain.rolling gap=0.12
  sparkle cells=top count=2 colour=#63ecff|#00c2ff dur=0.4 level=0.25+0.45v
on rain.hit.ground gap=0.06
  sparkle cells=bottom count=1 colour=#00c2ff dur=0.3 level=0.6
on rain.hit.robot gap=0.08
  flash   cells=middle colour=#63ecff dur=0.15 level=0.4
on robot.intro
  sweep   dir=up colour=#e5603c dur=0.9
roll robot.motion
roll robot.leg.swing
roll robot.leg.compress
on robot.step gap=0.15
  ripple  from=bottom+c colour=#c35233 dur=0.35 level=0.8
on robot.collision gap=0.2
  flash   cells=middle colour=#e5603c dur=0.25 attack=0.01
  flash   cells=middle colour=#ffffff dur=0.1 attack=0.01
feel on letter.knock.thunderclap
  rumble  wave=amBX_thunder level=0.6 dur=0.8
  fan     level=0.5 dur=0.2 release=0.6
feel on letter.knock gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.1
feel on robot.step gap=0.25
  rumble  wave=amBX_thud level=0.35 dur=0.1
feel on robot.collision gap=0.3
  rumble  wave=amBX_hit level=0.4 dur=0.1
