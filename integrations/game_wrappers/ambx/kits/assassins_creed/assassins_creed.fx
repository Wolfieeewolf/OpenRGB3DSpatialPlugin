# Assassin's Creed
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

event sprinting_start until sprinting_stop
  fan 0.3 attack=600 release=800 from=movement

event throw_knife
  rumble shot 0.35 speed=0.3 hold=40 release=80

event punch
  rumble hit 0.5 speed=0.3 hold=60 release=120

event sword_attack
  rumble hard 0.45 speed=0.3 hold=60 release=120

event assassinate
  rumble hard 0.9 speed=0.3 hold=150 release=300
  light #ff1800 0.6 hold=120 release=500

event eagle_vision_start until eagle_vision_stop
  light #2070d0 0.55 attack=300 release=400

event leap_of_faith_start until leap_of_faith_stop
  fan 1 attack=400 release=600
