/* Standalone regression: link the portable core with -DG1_APP_HOST and libm. */
#include <assert.h>
#include <stdio.h>
#include "../core/internal.h"

static unsigned panics, ons;
static int32_t lr[2 * CTRL];

static void sent(uint8_t status, uint8_t note, uint8_t vel)
{
    if ((status & 0xf0) == 0xb0 && note == 123 && !vel) panics++;
    if ((status & 0xf0) == 0x90 && vel) ons++;
}

static void tap(int button)
{
    h1_button(button, 1);
    h1_button(button, 0);
}

static void start(int mode)
{
    h1_init(44100);
    h1_midi_out(sent);
    st.seq[0] = mode;
    st.seq[5] = CLICK_ON;                        /* runs even with transport stopped */
    st.seq[6] = 0;
}

static void note(void)
{
    h1_midi(0x90, 60, 100);
    for (int i = 0; i < 50; i++) h1_render(lr, CTRL);
    assert(h1_voices_active());
}

static void fault(void)
{
    unsigned before = panics, played = ons;
    h1_render(lr, 1);                            /* partially consumed audio block */
    tap(H1_BTN_REC);
    tap(H1_BTN_PLAY);
    for (int i = 0; i < 64; i++) h1_midi(0x90, 64, 100);
    h1_encoder(H1_ENC_PRESET, 1);                /* overflow selection and panic cut */
    assert(h1_overflows() && h1_events_pending());
    h1_control_fault();
    for (int i = 0; i <= 44100 / CTRL; i++) {
        h1_render(lr, CTRL);
        for (int j = 0; j < 2 * CTRL; j++) assert(!lr[j]);
        assert(h1_loop_quiet() && !h1_taking());
        assert(!h1_events_pending() && !h1_voices_active());
        if (!i) {
            h1_control_fault();
            h1_panic();
            tap(H1_BTN_PLAY);
            tap(H1_BTN_REC);
            h1_midi(0x90, 67, 100);
        }
    }
    assert(h1_silent() && panics == before + 1 && ons == played);
}

int main(void)
{
    SeqInfo si;
    uint32_t size;
    start(SEQ_LOOP);
    note();
    h1_encoder(H1_ENC_PRESET, 1);
    h1_render(lr, CTRL);
    assert(h1_events_pending());                 /* fade in progress */
    fault();

    start(SEQ_LOOP);
    tap(H1_BTN_REC);
    h1_render(lr, CTRL);
    assert(!h1_loop_quiet() && !h1_taking());
    fault();

    start(SEQ_LOOP);
    tap(H1_BTN_REC);
    note();
    assert(h1_taking());
    fault();
    assert(h1_loop(&size) && size == 12 + 2 * 8); /* held note closed */

    start(SEQ_LOOP);
    tap(H1_BTN_REC);
    note();
    h1_midi(0x80, 60, 0);
    tap(H1_BTN_PLAY);
    h1_render(lr, CTRL);
    assert(h1_loop_quiet());
    unsigned before = ons;
    tap(H1_BTN_PLAY);
    for (int i = 0; i < 44100 / CTRL; i++) h1_render(lr, CTRL);
    assert(ons > before && !h1_loop_quiet() && !h1_taking());
    fault();

    start(SEQ_STEP);
    tap(H1_BTN_REC);
    note();
    tap(H1_BTN_PLAY);
    h1_render(lr, CTRL);
    eng_seq_info(&si);
    assert(si.write && si.playing);
    fault();
    puts("control fault: ok");
}
