# Shared by every letter: title, menu, the letter appearing, the portal to the next letter.
# Loaded after the letter files, so a letter can override any of these.
scene *

# ---- title and menu
on set.Title
  bed     top=#024000 mid=#1eb488 bottom=#024000 level=0.12 fade=1.5
on title.intro
  sweep   dir=up colour=#1eb488 dur=1.2 width=0.6 level=0.6
  spin    colours=#d56f62,#e2d43a,#1eb488,#6393f4,#eb9536,#a697fc dur=3 turns=1 ease=both layer=middle blend=0.4 level=0.6 at=0.6
on title.outro
  sweep   dir=away colour=#1eb488 dur=0.8 level=0.6
on set.Menu
  bed     top=#2f170e mid=#5c3611 bottom=#2f170e level=0.12 fade=1
on menu.appear.letter gap=0.05
  sparkle cells=middle count=1 colour=#d56f62|#e2d43a|#1eb488|#6393f4|#eb9536|#a697fc dur=0.5 level=0.7
roll menu.appear.rolling

# ---- every letter: it pops when touched, the portal tab appears, opens, and you go through
on letter.pop
  ripple  from=core+middle colour=letter.face dur=0.6 speed=4 level=0.8
on portal.activate
  sparkle cells=top count=3 colour=#ffffff dur=0.8 level=0.6
on portal.expand
  sweep   dir=in colour=#ffffff dur=1.0 width=0.6 level=0.5
on portal.explode*
  flash   cells=all colour=#ffffff dur=0.6 attack=0.02 level=0.8
feel on portal.explode*
  fan     level=0.6 dur=0.25 release=0.7
  rumble  wave=amBX_thud level=0.35 dur=0.15

# ---- touching things: a soft knock when you grab a part of a letter (not the view, tabs
# or labels); nothing for taps, voice lines or turning the view
feel on grab.DepthContainer
feel on grab.NavTab*
feel on grab.Label
feel on grab.DisplayLetter
feel on grab.*
  rumble  wave=amBX_hit level=0.12 dur=0.06

# ---- anything not listed above does nothing (no generic guesses)
on *
roll *
feel on *
feel roll *
