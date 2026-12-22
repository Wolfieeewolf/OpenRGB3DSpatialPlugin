# Shared by every letter: title, menu, the letter appearing, the portal to the next letter.
# Loaded after the letter files, so a letter can override any of these.
scene *

# ---- title and menu
on title.intro
  spin    colours=#d56f62,#e2d43a,#1eb488,#6393f4,#eb9536,#a697fc dur=5 turns=0.8 ease=both blend=0.6 level=0.7
on title.outro
  sweep   dir=away colour=#1eb488 dur=1.2 width=0.7 level=0.6
on menu.appear.letter gap=0.08
  sparkle cells=middle,top count=1 colour=#d56f62|#e2d43a|#1eb488|#6393f4|#eb9536|#a697fc dur=1.4 level=0.6

# ---- every letter: it pops when touched, the portal tab appears, opens, and you go through
on letter.pop
  ripple  from=at colour=letter.face dur=1.0 speed=3 level=0.8
on portal.activate
  sweep   dir=down cells=top,middle+right colour=link~white dur=1.0 level=0.45
on portal.expand*
  sweep   dir=in colour=link~white dur=1.2 width=0.7 level=0.6
on portal.explode*
  sweep   dir=away colour=link~white dur=1.2 width=0.8 level=0.75
feel on portal.explode*
  fan     level=0.5 dur=0.25 release=0.8 pan=none
  rumble  wave=amBX_soft level=0.25 dur=0.3 pan=none

# ---- a small glow under the finger, so every touch is answered
on tap gap=0.15
  spot    from=touch size=0.7 colour=letter.face~white dur=0.7 level=0.3

# ---- a soft knock on the finger's side when you take hold of a part of a letter (not the view,
# the tabs or the labels)
feel on grab.DepthContainer
feel on grab.NavTab*
feel on grab.Label
feel on grab.DisplayLetter
feel on grab.*
  rumble  wave=amBX_hit level=0.12 dur=0.06
