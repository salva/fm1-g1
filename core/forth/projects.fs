\ Project browser. Only the release gate and outstanding request outlive
\ the modal child. Panel delivery still records edges on consumed scans.

: changed ( -- u ) buttons prev-buttons xor ;
: down ( -- u ) changed buttons and ;

\ Exact chord, either simultaneous or EDIT first. No key may have been
\ held on either side of the edge, including a key released this scan.
: entry? ( -- flag )
    buttons EDIT SAVE or =
    prev-buttons 0= prev-buttons EDIT = or and
    keys prev-keys or 0= and ;

: enter ( -- )
    consume true gate!
    prev-buttons EDIT = if cancel-edit then
    blocked? if "G1FS READ ONLY" notice else
    busy? if "STOP AND RETRY" notice else
    open-child if 1 slot! 0 confirm! else "STOP AND RETRY" notice then
    then then ;

: outside ( -- )
    \ Ordinary SAVE retries on release, never on a swallowed chord.
    changed prev-buttons and SAVE and 0 <> if retry-save then
    entry? if enter then ;

: leave-browser ( -- )
    close-child true gate! ;

\ Limit the signed turn before adding, even for INT_MIN and INT_MAX.
: bounded-turn ( u -- u )
    dup 0 31 - < if drop 0 31 - then
    dup 31 > if drop 31 then ;

: move-slot ( -- )
    delta bounded-turn slot@ +
    dup 1 < if drop 1 then
    dup 32 > if drop 32 then
    slot! 0 confirm! ;

: update-selection ( -- )
    \ Any motion cancels, even against a stop. At rest the second press
    \ is valid through 3000 ms inclusive, including across tick wrap.
    delta 0 <> if move-slot else
        confirm@ 0 <> if
            now confirmed-at@ elapsed 3000 u>
            slot@ revision version@ <> or if 0 confirm! then
        then
    then ;

\ Store confirmation as the legacy display code (operation minus one).
: prompt ( -- text )
    confirm@ COPY 1 - = if "SAVE REPLACE?" else
    confirm@ LOAD 1 - = if "EDIT LOAD?" else
    confirm@ DELETE 1 - = if "REC DELETE?" else
    slot@ exists? if "EDIT SAVE REC" else "EMPTY SAVE" then
    then then then ;

: show ( -- ) slot@ prompt numbered-notice ;

: ask ( u -- )
    1 - confirm! now confirmed-at! slot@ revision version! show ;

\ A reservation already owns the input stream, even if capture must
\ retry. Copy the selection before retiring the child.
: send-request ( u -- )
    slot@ version@ submit
    dup valid? if
        ticket! slot@ waiting-slot! close-child
    else
        drop leave-browser "G1FS ERROR" notice
    then ;

: empty-slot ( u -- )
    0 confirm!
    dup COPY = if
        slot@ revision version! send-request
    else
        drop show
    then ;

: request ( u -- )
    busy? if drop "BUSY" notice else
        slot@ exists? if
            dup 1 - confirm@ = if send-request else ask then
        else
            empty-slot
        then
    then ;

: browse ( -- )
    \ HOME wins even in a combination. Other actions need a lone edge.
    down HOME and 0 <> if leave-browser "HOME" notice else
        update-selection
        down SAVE = if COPY request else
        down EDIT = if LOAD request else
        down REC = if DELETE request else show
        then then then
    then ;

: dispatch ( -- )
    gate@ if
        consume
        buttons keys or 0= if false gate! then
    else
        pending? if consume waiting-slot@ "SAVING" numbered-notice else
        active? if consume browse else outside then then
    then ;

\ A durable work image alone does not mean COPY published the slot.
\ Successful LOAD has no toast; the native restart latch survives ack.
: outcome ( -- )
    result-status CANCEL = if "SAVE CANCELLED" notice else
    result-status SPACE = if "NO SPACE" notice else
    result-status OK <> if "G1FS ERROR" notice else
    result-op COPY = if "PROJECT SAVED" notice else
    result-op DELETE = if "DELETED" notice then
    then then then then ;

: finish ( -- )
    result? if
        result-ticket ticket@ = if
            true gate! outcome ticket@ ack 0 waiting-slot!
        else
            \ No later scan can repair a broken mailbox association.
            fault
        then
    then ;

: app.scan ( -- ) tick encoders dispatch panel midi master render ;
: app.resume-services ( -- ) feedback storage finish ;
