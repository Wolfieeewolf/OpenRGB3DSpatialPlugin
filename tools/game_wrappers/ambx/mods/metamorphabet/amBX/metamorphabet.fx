# Metamorphabet amBX effects. Edited live: the bridge reloads when any of these files is saved.
#
# One file per letter in fx/ (lights and feel together), then fx/common.fx (title, menu,
# portals). Nothing is copied from the screen: every light is an authored effect for a moment
# in the game, over a dim "bed" of the scene's colours. Fan and rumble are short hits for real
# physical moments (stomps, knocks, gusts) and for what the player does (grabbing, tugging,
# spinning, blowing). Anything not listed does nothing.
#
# Room: a 3x3x3 cube, three heights (top, middle, bottom) of nine spots (front row = by the
# screen). Use top for sky / flying things, middle for the main object, bottom for ground,
# feet and bounces.
#
#   scene <letter>   following rules only apply in that letter ("scene *" = any)
#   on   <pattern> [min= max= gap=]   one-shot: a sound event, phase.<letter>.<phase>, set.<letter>,
#                    grab.<Part> / release.<Part>, tap
#   roll <pattern> [...]   sustained (sound, or drag.<Part> while dragging), every ~100 ms, v = level
#   feel on|roll <pattern> [...]   the same for fan and rumble (a separate pass)
#   min/max: only when the event value v is in range; gap: at most once per gap seconds
#   (feel rules default to gap=0.2). First matching rule wins (per pass).
#
# Light steps (key=value; numbers can use v, e.g. 0.2+0.6v; P = this phase's length):
#   bed     top= mid= bottom= (or colour=) level= fade=   the scene's dim background
#   flash   cells= colour= dur= level= attack=
#   ripple  from=<cells> colour= dur= speed= level=
#   sweep   dir=lr|rl|up|down|away|toward|out|in colour= dur= width= level=
#   chase   dir=... colour= dur= rate= width=
#   sparkle cells= count= colour= dur=
#   orbit   colour= dur= turns= tail= dir=cw|ccw layer= climb=
#   spin    colours=a,b,c.. dur= turns= ease=up|down|both|none layer= blend=
#   cycle   colours=a,b,c.. dur= loops= cells= blend=
#   strobe  cells= colour= dur= rate=
#   spinner colours=a,b,c.. rps= inertia= hold= layer= dir=   (turns while a roll lasts)
#   ambient colour= level= hold=      clear
# Feel steps: fan level= dur= attack= release=   rumble wave= level= dur= speed=
#   waves: amBX_thud hit shot boing crash explosion rattle road engine quake thunder
# Any step: at=<s> delay, repeat=<n> every=<s>
# Colours: #rrggbb | palette name | a|b|c (one at random) | obj (the touched object's own
#   colour, from the game) ; "~x" = fallback
# Cells: all | top middle bottom | front centre back | left mid right | ring core |
#        nw n ne w c e sw s se | rand | step ;  "," = or, "+" = and

include fx/A.fx
include fx/B.fx
include fx/C.fx
include fx/D.fx
include fx/E.fx
include fx/F.fx
include fx/G.fx
include fx/H.fx
include fx/I.fx
include fx/J.fx
include fx/K.fx
include fx/L.fx
include fx/M.fx
include fx/N.fx
include fx/O.fx
include fx/P.fx
include fx/Q.fx
include fx/R.fx
include fx/S.fx
include fx/T.fx
include fx/U.fx
include fx/V.fx
include fx/W.fx
include fx/X.fx
include fx/Y.fx
include fx/Z.fx
include fx/common.fx
