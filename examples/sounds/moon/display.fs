\ A quiet moon. The live output brightens the halo.
: draw ( -- )
  1 cells                 \ v0 belongs to this animation session.
  120 v0!                 \ Screen centre, shared by both axes.
  v0@ v0@ 86 level glow
  v0@ v0@ 38 0.75 disc
  ext0 ext1
;
