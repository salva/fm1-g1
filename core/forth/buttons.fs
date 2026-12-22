\ Control: produce the front-panel LED mask from the latest musical state.
\ A button number is a bit position, not a mask. No drawing or audio writes.

: lit ( button -- )
    1 swap lshift mask@ or mask!
;

: page-lights ( -- )
    page PG_HOME <> page PG_BUTTONS < and if
        page page-button lit
    then
    \ The arp flashes on the beat, but stays lit on its own page.
    arp? if
        page PG_ARP = beat 0.25 f< or if H1_BTN_ARP lit then
    then
    hud?  if H1_BTN_EDIT lit then
    hold? if H1_BTN_SEL  lit then
    octave 0 < if H1_BTN_OCTDN lit then
    octave 0 > if H1_BTN_OCTUP lit then
;

: loop-lights ( -- )
    \ Overdub and record light both buttons. Arming blinks only REC.
    loop-state LOOP_REC = loop-state LOOP_DUB = or recording!
    recording@ loop-state LOOP_PLAY = or if H1_BTN_PLAY lit then
    loop-state LOOP_ARMED = seconds 2.5 f* fraction 0.5 f< and
    recording@ or if H1_BTN_REC lit then
;

0 mask!
page-lights
mode SEQ_LOOP = if
    loop-lights
else
    playing if H1_BTN_PLAY lit then
    write   if H1_BTN_REC  lit then
then
