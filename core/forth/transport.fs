\ Render: the bottom strip of the screen. Coordinates and ink are FP32.
\ LOOP uses a progress line; STEP fits the pattern into 232 pixels.
\ The VM owns these named slots only for this invocation.

: blink? ( -- flag )
    seconds 2.0 f* fraction 0.5 f<
;

: layer-dots ( -- )
    0 layer!
    begin layer@ layer-count < layer@ NLAYER < and while
        8.0 layer@ i>f 7.0 f* f+   230.0 2.2
        \ Only the newest layer blinks while a take is open.
        taking? 0 <> layer@ layer-count 1 - = and if
            blink? if 1.0 else 0.3 then
        else 0.75 then
        disc
        layer@ 1 + layer!
    repeat
;

: loop-strip ( -- )
    loop-state LOOP_ARMED = if
        blink? if H1_PAL_WHITE lamp then
    else
        loop-state LOOP_EMPTY <> loop-state LOOP_IDLE <> and if
            loop-state LOOP_PLAY = playback!
            0.0 238.5 240.0 loop-pos f* 238.5 2.0
            playback@ if 0.6 else 1.0 then line
            playback@ if H1_PAL_GREEN else H1_PAL_RED then lamp
            layers? if layer-dots then
        then
    then
;

: pattern-visible? ( -- flag )
    \ An empty, stopped pattern stays hidden away from the SEQ page.
    playing write or page PG_SEQ = or visible!
    0 step!
    begin step@ nsteps < visible@ 0= and while
        step@ note? visible!
        step@ 1 + step!
    repeat
    visible@
;

: layout ( -- )
    bars 1 > if 5.0 else 0.0 then gap!
    232.0 gap@ bars 1 - i>f f* f- nsteps i>f f/ pitch!
    pitch@ 1.0 f- floor 1.0 3.0 clamp width!
;

: notch ( -- )
    step@ note? if
        7.0 height! 0.85 ink!
    else
        \ Empty steps still show the meter: bar, beat, subdivision.
        step@ per-bar mod grid * accent strength!
        strength@ 2 = if
            4.0
        else
            strength@ if 3.0 else 2.0 then
        then height!
        strength@ if 0.5 else 0.3 then ink!
    then
    playing 0 <> step@ at = and if
        step@ note? if 10.0 else 5.0 then height!
        1.0 ink!
    then
;

: cursor-dot ( -- )
    0.45 0.55 seconds 2.2 f* fraction 0.6 f< if 1.0 else 0.0 then f* f+
    ink@ swap maximum ink!
    height@ 4.0 maximum height!
    x@ width@ 0.5 f* f+ 0.5 f- center!
    G_PAINT blend center@ 224.0 3.0 0.0 disc
    G_MAX   blend center@ 224.0 1.6 1.0 disc
;

: paint-step ( -- )
    4.0 step@ i>f pitch@ f* f+ gap@ step@ per-bar / i>f f* f+
    pitch@ width@ f- 0.5 f* f+ 0.5 f+ floor x!
    notch
    write 0 <> playing 0= and step@ cursor = and if cursor-dot then
    \ Erase a one-pixel border so the artwork never obscures the mark.
    G_PAINT blend
    x@ 1.0 f- 238.0 height@ f- width@ 2.0 f+ height@ 2.0 f+ 0.0 rect
    G_MAX blend
    x@ 239.0 height@ f- width@ height@ ink@ rect
;

mode SEQ_LOOP = if
    loop-strip
else
    pattern-visible? 0 <> nsteps 0 > and if
        layout
        0 step!
        begin step@ nsteps < while
            paint-step
            step@ 1 + step!
        repeat
    then
then
