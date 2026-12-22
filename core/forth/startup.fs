\ Program slots follow the firmware's native word tables. Keep this order.
: panel
    "transprt.bc" program
    "buttons.bc"  program
    "policy.bc"   program ;

: animations
    "cozy.bc"   program   "orbit.bc" program
    "koi.bc"    program   "haunt.bc" program
    "tide.bc"   program   "pip.bc"   program
    "bonk.bc"   program   "urchin.bc" program
    "twang.bc"  program   "lava.bc"  program
    "knot.bc"   program   "ink.bc"   program
    "bard.bc"   program   "turbo.bc" program
    "tilt.bc"   program   "plunk.bc" program ;

\ Reorder these names to change the instrument menu.
: instruments
    "cozy.pr"  preset   "orbit.pr"  preset
    "koi.pr"   preset   "haunt.pr"  preset
    "moon.pr"  preset   "tide.pr"   preset
    "pip.pr"   preset   "bonk.pr"   preset
    "urchin.pr" preset  "twang.pr"  preset
    "lava.pr"  preset   "knot.pr"   preset
    "ink.pr"   preset   "bard.pr"   preset
    "turbo.pr" preset   "tilt.pr"   preset
    "plunk.pr" preset ;

: sounds
    instruments
    "mixed.sm" mixed
    "drums.sm" drums ;

panel animations sounds
engine
\ Remove either optional output to disable it.
midi-out stems
project ui
