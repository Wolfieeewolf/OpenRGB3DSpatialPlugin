# Metamorphabet amBX effects. Read again within a second when any of these files is saved.
#
# One file per letter in fx/ (lights and feel together), then fx/common.fx (title, menu, portals).
# Nothing is copied from the screen: every effect is made for one moment of the game, in the
# colours of the thing it is about and at the place where that thing is. Light changes are soft:
# they rise gently and fade slowly. The punch belongs to rumble, wind to the fans. Anything not
# listed does nothing.
#
# Room: a 3x3x3 cube, three heights (top, middle, bottom) of nine spots (front row = by the
# screen). Top = sky and flying things, middle = the main object, bottom = ground, feet, bounces.
#
#   scene <letter>   the following rules only apply in that letter ("scene *" = any)
#   on   <pattern> [min= max= gap=]   one-shot: a sound event, phase.<letter>.<phase>, set.<letter>,
#                    grab.<Part> / release.<Part>, tap, <roll>.start (a roll begins)
#   roll <pattern> [...]   lasts as long as the game keeps sending it: a sustained sound,
#                    drag.<Part>, or hook.<thing>: something that moves or a value from the game
#   feel on|roll <pattern> [...]   the same for fan and rumble (a separate pass)
#   A sound the game sends at no volume (v under 0.02) does nothing.
#   min/max: only when the event value v is in range; gap: at most once per gap seconds
#   (feel on 0.2, feel roll 0.05). First matching rule wins (per pass).
#
# Numbers can use v, the event's value 0..1 (0.2+0.6v), or P, the length of the phase that just
# began (0.5P). Any step: at=<s> delay, repeat=<n> every=<s>
#
# Light steps, all with colour= level= dur= attack= cells= layer=top|middle|bottom:
#   flash                       all the cells together
#   spot     size=              around a place, fading with distance
#   ripple   from= speed=       a ring that spreads
#   sweep    dir=lr|rl|up|down|away|toward|out|in width=     one wave through the room
#   chase    dir=... rate= width=                            wave after wave
#   sparkle  count=             single cells, one after the other
#   orbit    turns= tail= climb= dir=cw|ccw                  a comet round the room
#   spin     colours=a,b,c turns= ease=up|down|both|none blend=   coloured blades turning
#   cycle    colours=a,b,c loops= blend=                     the cells step through the colours
#   spinner  colours=a,b,c rps= inertia= hold= blend= dir=   a wheel that turns while a roll lasts
#   bed      colour= (or top= mid= bottom=) level= fade=     the scene's dim background; the
#            colour bg follows the game's own background, which is what every letter starts with
# On any light: near=<size> only around a place, nearx=<size> the same for a whole column;
#   depth= how much reaches the next row back; to=<place> it travels there; colour2= it turns into
# Feel steps:
#   fan      level= dur= attack= release= pan=
#   rumble   wave= level= dur= speed= pan=
#   waves: amBX_hit thud shot boing crash explosion rattle road engine quake thunder soft
# Places (from=, to=, pan=): at (where the event is; the default) | touch (the finger) |
#   step (left foot, right foot) | hook.<thing> (where it is now) | cells. pan=none = all round
# Colours: #rrggbb | palette name | white | black | bg | obj (the thing's own colour, from the
#   game) | self (named after the event) | hook.<thing> ; a|b|c = one at random ; a~b = a if known,
#   else b. The default is obj~self
# Cells: all | top middle bottom | front centre back | left mid right | ring core |
#        nw n ne w c e sw s se | rand ;  "," = or, "+" = and
#
# The engine smooths every light and allows no more than three flashes in any second, whatever
# these files say.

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
