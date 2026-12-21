/* Standalone regression: link with the portable core and libm. */
#include <assert.h>
#include <stdio.h>
#include "../core/internal.h"

static unsigned out_panics, receiver_held;

static void sent(uint8_t status, uint8_t d1, uint8_t d2)
{
    if (status == 0x96 && d1 == 65 && d2)
        receiver_held = 1;
    if (status == 0x86 && d1 == 65)
        receiver_held = 0;
    if ((status & 0xf0) == 0xb0 && d1 == 123 && !d2) {
        if (status == 0xb6) receiver_held = 0;
        out_panics++;
    }
}

static void render(int blocks)
{
    int32_t lr[2 * CTRL];
    while (blocks--) h1_render(lr, CTRL);
}

static void fill(void)
{
    uint32_t before = h1_overflows();
    for (int i = 0; i < 63; i++)
        h1_midi(0x96, 60 + i % 8, 100);
    assert(h1_events_pending() && h1_overflows() == before);
}

static void gated(int note, int inst)
{
    int count = 0;
    for (int i = 0; i < NVOICE; i++)
        if (voices[i].gate) {
            assert(voices[i].note == note && PART_INST(voices[i].part) == inst);
            count++;
        }
    assert(count == (note >= 0));
}

int main(void)
{
    h1_init(44100);
    h1_midi_out(sent);
    opt[OPT_CHAN] = 7;
    opt[OPT_PEDAL] = 1;
    assert(!h1_events_pending() && !h1_overflows());

    /* Ordinary CC123 stays channel-filtered and FIFO, and is never echoed. */
    h1_midi(0x96, 60, 100);
    h1_midi(0xb0, 123, 0);
    render(1);
    gated(60, 0);
    h1_midi(0xb6, 123, 0);
    h1_midi(0x96, 61, 100);
    render(1);
    gated(61, 0);
    assert(!out_panics);
    eng_post(EV_PANIC, 0);
    render(1);
    assert(out_panics == 1);

    /* Emergency release is independent of CHAN and queue space. A stale
     * note must not even start a take; a fresh note survives the cut. */
    eng_post(EV_REC, 0);
    h1_midi(0x96, 62, 100);
    h1_panic();
    render(1);
    gated(-1, 0);
    assert(h1_events_pending() && !h1_taking() && !h1_loop_quiet());
    eng_post(EV_REC, 0);
    render(1);
    assert(!h1_events_pending() && h1_loop_quiet());
    h1_midi(0xb6, 64, 127);
    h1_midi(0x96, 62, 100);
    h1_midi(0x86, 62, 0);
    render(1);
    gated(62, 0);
    h1_midi(0x96, 63, 100);
    h1_midi(0xb6, 64, 127);
    h1_panic();
    h1_midi(0x96, 64, 100);
    render(1);
    gated(64, 0);
    h1_midi(0x86, 64, 0);
    render(1);
    gated(-1, 0);

    /* A lost release alone triggers recovery, including across ring wrap. */
    eng_post_note(1, 65, 100, 0);
    render(1);
    gated(65, 0);
    assert(receiver_held);
    fill();
    eng_post_note(0, 65, 0, 0);
    assert(h1_overflows() == 1);
    render(1);
    gated(-1, 0);
    assert(!h1_events_pending() && !receiver_held);

    /* A queued preset starts a fade, so recovery spans several blocks.
     * The final full-ring selection still precedes newly accepted notes. */
    st.seq[6] = 0;
    h1_encoder(H1_ENC_PRESET, 1);
    for (int i = 0; i < 62; i++) h1_midi(0x96, 60, 100);
    h1_encoder(H1_ENC_PRESET, 1);
    h1_encoder(H1_ENC_PRESET, 1);
    assert(h1_overflows() == 3 && st.inst == 3);
    h1_panic();
    render(1);
    assert(h1_events_pending());
    h1_midi(0x96, 68, 100);
    render(60);
    gated(68, 3);
    assert(!h1_events_pending() && h1_overflows() == 3);
    h1_encoder(H1_ENC_PRESET, 1);
    render(1);
    assert(h1_events_pending());                 /* queue empty, instrument still fading */
    h1_midi(0x96, 69, 100);
    h1_panic();
    render(30);
    gated(-1, 0);
    assert(!h1_events_pending());
    unsigned before = out_panics;
    h1_panic();
    assert(h1_events_pending());
    render(1);
    gated(-1, 0);
    assert(!h1_events_pending() && out_panics == before + 1);
    fill();
    h1_panic();
    h1_init(44100);
    render(1);
    gated(-1, 0);
    assert(!h1_events_pending() && !h1_overflows());
    puts("panic: ok");
}
