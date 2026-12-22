/* Exercise both renderers against exactly the same private UI snapshot. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define G1_NATIVE_PANEL 1
#include "../core/ui.c"
#define draw_seq_mark forth_mark
#define h1_button_leds forth_buttons
#include "../core/forth/transport.inc"
#include "../core/forth/buttons.inc"
#undef draw_seq_mark
#undef h1_button_leds

static unsigned polls;
static void control_pass(void)
{
    /* A real Render suspension can happen inside any instrument word.
     * Exercise nested execution while transport locals and returns are live. */
    ++polls;
    assert(forth_buttons() == h1_button_leds());
}

int main(void)
{
    static uint8_t expected[sizeof g_fb_w];
    h1_init(44100);
    for (int i = 0; i < 2048; ++i) {
        page = i % NPAGE;
        st.octave = i % 5 - 2;
        st.hud = (i >> 2) & 1;
        st.keys[3] = i & 1;
        st.inst = i % NINST;
        st.ip[st.inst].arp[0] = i % 7;
        tsec = i / 41.0f;
        vis.beat = (i % 16) / 16.0f;
        seq.mode = i < 512 ? SEQ_LOOP : SEQ_STEP;
        seq.loop_state = i % 6;
        seq.loop_pos = (i % 256) / 256.0f;
        seq.nsteps = 8 << (i % 4);
        seq.bars = 1 << ((i / 4) % 4);
        seq.per_bar = seq.nsteps / seq.bars;
        seq.playing = (i >> 4) & 1;
        seq.write = (i >> 5) & 1;
        seq.at = i % seq.nsteps;
        seq.cursor = (i * 3) % seq.nsteps;
        layers_n = i % (NLAYER + 1);
        layer_rec_was = (i >> 3) & 1;
        st.seq[6] = (i >> 4) & 1;
        for (int j = 0; j < NSTEP; ++j)
            st.steps[j][0] = i % 7 && (j + i) % 3 ? 60 : 0;
        assert(h1_button_leds() == forth_buttons());
        memset(g_fb, i, sizeof expected);
        draw_seq_mark();
        memcpy(expected, g_fb, sizeof expected);
        memset(g_fb, i, sizeof expected);
        h1_while_drawing(control_pass);
        forth_mark();
        h1_while_drawing(NULL);
        assert(!memcmp(expected, g_fb, sizeof expected));
    }
    assert(polls);
    printf("panel: 2048 matching frames and LED masks, %u nested Control calls\n", polls);
}
