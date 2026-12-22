\ Control decisions. Each entry is a separate, bounded word with named
\ input cells and a single result. No addresses, callbacks or shared state.

entry slot ( current delta -- selected )
    current delta + dup 1 < if drop 1 then dup 32 > if drop 32 then

entry confirm ( pending elapsed moved -- valid )
    moved elapsed 3000 u> or if 0 else pending then

entry project ( request pending exists busy -- action )
    \ Requests: 1 save, 2 load, 3 delete. Actions: 0 ignore, 1 ask,
    \ 2 execute, 3 busy. Only a new save may proceed without a prompt.
    busy if 3 else
        exists if request pending = if 2 else 1 then
        else request 1 = if 2 else 0 then then
    then

entry prompt ( pending exists -- label )
    pending if pending else exists if 4 else 0 then then

entry collect ( reclaim after-gc stalled low -- needed )
    \ A published reclaim intent always wins. Otherwise leave a turn
    \ between victims for a pending snapshot to fit.
    reclaim if 1 else after-gc 0= stalled 0= and low and then

entry retry ( released asked previous -- retry )
    released asked previous 0= and or

entry autosave ( loop-dirty idle asked elapsed -- save )
    \ Explicit SAVE bypasses both gates. A changed loop need not wait
    \ for silence. Elapsed time is unsigned, including across tick wrap.
    asked if 1 else elapsed 350 u< 0= idle loop-dirty or and then

entry settings ( page column value linked -- effects )
    \ Bit mask: 1 change sequencer, 2 silence old channel, 4 unlatch,
    \ 8 mirror FX, 16 persist options, 32 pedal up, 64 unbend, 128 wheel off.
    : midi-reset ( -- mask )
        column OPT_CHAN = if 2 else
            value if 0 else
                column OPT_PEDAL = if 32 else
                column OPT_BEND = if 64 else
                column OPT_WHEEL = if 128 else 0 then then then
            then
        then
    ;
    page PG_SEQ = column 0= and if 1 else
    page PG_KEYS = column 3 = and value 1 <> and if 4 else
    page PG_FX = linked and if 8 else
    page PG_MIDI = if 16 midi-reset or else
    page PG_PLAY = if column 0= value 0= 0= and if 24 else 16 then else
    page PG_SETUP = if 16 else 0 then then then then then then

entry accelerate ( kind span -- enabled )
    kind PK_ENUM = kind PK_INT = span 16 < and or 0=

entry select ( layer editing cursor home -- target )
    \ SELECT priority: held layer, EDIT volume, STEP, tempo, page.
    layer if 1 else editing if 2 else cursor if 3 else home if 4 else 5 then then then then

entry announce ( where changed navigated layers -- messages )
    \ 1 layers, 2 instrument, 4 page. Either context change suppresses
    \ individual knob chatter for this scan.
    layers where changed or if 2 or then where navigated or if 4 or then

entry knob ( encoder changed quiet -- speak )
    changed quiet 0= and encoder H1_ENC_PRESET <> and encoder H1_ENC_ALGO <> and

entry usb ( message named -- label )
    \ Platform message numbers checked at the C boundary.
    message 3 = if named if 1 else 2 then else
    message 4 = if 3 else message 5 = if 4 else message 6 = if 5 else 0 then then then then

entry fps ( frames elapsed -- rate )
    elapsed if frames 1000 * elapsed 2 u/ + elapsed u/ else 0 then

entry millis ( micros frames -- average )
    micros frames u/ 500 + 1000 u/

entry load ( micros blocks budget -- percent )
    blocks if micros blocks u/ 100 * budget u/ else 0 then

entry traffic ( bytes frames -- kilobytes )
    bytes frames u/ 512 + 1024 u/

entry rectangles ( count frames -- average )
    count frames 2 u/ + frames u/
