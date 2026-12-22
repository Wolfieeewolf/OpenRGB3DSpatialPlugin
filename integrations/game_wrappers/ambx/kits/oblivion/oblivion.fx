# The Elder Scrolls IV: Oblivion
#
# How this game's own events and scenes feel. Edit it, save, start the game again.
# Events not listed here use the wrapper's standard effects. Listing one of those
# (hit_normal, fire_rifle, landed, player_death, ...) replaces it for this game.
#
#   event <name> [until <name>]     with "until": held until that event
#     fan <0-1>
#     rumble <shape> <0-1>          shapes: hit thud explosion shot road soft hard quake
#                                   engine crash boing rattle thunder
#     light #rrggbb <0-1>
#   Any line can add: attack= hold= release= (milliseconds)   speed=<0-1> (rumble)
#     cells=front|sides|back or nw,n,ne,w,c,e,sw,s,se        from=movement (fan: blows
#     from the way the player moves)
#
#   scene <name>                    cues against the scene's own seconds
#     <seconds> left=<0-1> right=<0-1> fan=<0-1>

# A spell gathers behind you and leaves to the front, in three steps.
event cast_1
  light #785aff 0.8 attack=40 hold=60 release=260 cells=back
  fan 0.6 attack=100 hold=350 release=600
  rumble soft 0.35 speed=0.4 hold=200 release=150

event cast_2
  light #785aff 0.85 attack=40 hold=60 release=280 cells=sides

event cast_3
  light #785aff 1 attack=40 hold=100 release=450 cells=front
  rumble hit 0.6 speed=0.4 hold=90 release=160

event tired
  rumble soft 0.35 speed=0.2 hold=350 release=350

event sneak_start until sneak_stop
  light #000000 0.55 attack=500 release=500
