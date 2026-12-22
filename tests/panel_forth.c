/* Exercise both renderers against exactly the same private UI snapshot. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define G1_NATIVE_PANEL 1
#define policy_settings native_settings
#define policy_select native_select
#define policy_accelerate native_accelerate
#include "../core/ui.c"
#undef policy_settings
#undef policy_select
#undef policy_accelerate
#include "../core/forth/policy.inc"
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
    assert(policy_settings(PG_MIDI, OPT_PEDAL, 0, 0) == (16 | 32));
}

static void check_policy(void)
{
    for (int pg = 0; pg < NPAGE; ++pg)
        for (int i = 0; i < 4; ++i)
            for (int v = 0; v <= 255; ++v)
                for (int linked = 0; linked < 2; ++linked)
                    assert(policy_settings(pg, i, v, linked) == (unsigned)native_settings(pg, i, v, linked));
    for (int i = 0; i < 16; ++i) {
        int a = i & 1, b = i >> 1 & 1, c = i >> 2 & 1, d = i >> 3;
        assert(policy_select(a,b,c,d) == (unsigned)native_select(a,b,c,d));
        assert(policy_announce(a,b,c,d) == (unsigned)(d | (a || b ? 2 : 0) | (a || c ? 4 : 0)));
        assert(policy_collect(a,b,c,d) == (a || (!b && !c && d)));
        assert(policy_autosave(a,b,c,349+d) == (c || (d && (a || b))));
        for (int k = 0; k < H1_NENC; k++)
            assert(policy_knob(k,a,b) == (a && !b && k != H1_ENC_PRESET && k != H1_ENC_ALGO));
    }
    for (int span = 0; span < 256; ++span)
        for (int k = 0; k <= 8; ++k)
            assert(policy_accelerate(k, span) == (unsigned)native_accelerate(k, span));
    assert(policy_confirm(2, 3000, 0) == 2 && !policy_confirm(2, 3001, 0));
    assert(!policy_confirm(2, UINT32_MAX, 0) && !policy_confirm(2, 0, 1));
    assert(policy_slot(1, -10) == 1 && policy_slot(31, 10) == 32);
    assert(policy_project(3, 1, 1, 0) == 1 && policy_project(3, 3, 1, 0) == 2);
    assert(!policy_project(3, 3, 0, 0) && policy_project(3, 3, 1, 1) == 3);
    assert(policy_usb(3, 0) == 2 && policy_usb(3, 1) == 1 && policy_usb(6, 0) == 5);
    assert(!policy_load(1, 0, 5804) && !policy_fps(1, 0));
    assert(policy_load(2902, 1, 5804) == 50 && policy_fps(100, 2500) == 40);
    assert(policy_millis(3000, 2) == 2 && policy_traffic(3072, 2) == 2);
    assert(policy_rectangles(5, 2) == 3 && policy_millis(0x80000000u, 2) == 1073742);
}

static void check_select(void)
{
    const char *name;
    int lo, hi;
    page = PG_HOME;
    seq.mode = SEQ_STEP;
    seq.write = 1;
    seq.nsteps = 16;
    seq.cursor = 3;
    lv_play = 1;
    lv_key = 0;
    lv_key_fired = 0;
    btn_held = 1u << H1_BTN_EDIT;
    btn_fired[H1_BTN_EDIT] = 0;
    h1_encoder(H1_ENC_SELECT, 1);
    assert(lv_key_fired && !btn_fired[H1_BTN_EDIT]);
    assert(h1_control(H1_ENC_SELECT, &lo, &hi, &name, NULL) == 4);
    assert(!strcmp(name, "STEP") && lo == 1 && hi == 16);
    h1_control_set(H1_ENC_SELECT, 37);
    assert(btn_fired[H1_BTN_EDIT] && seq.cursor == 3 && INST_VOL(st.inst) == 37);
    assert(h1_control(H1_ENC_SELECT, &lo, &hi, &name, NULL) == 37);
    assert(!strcmp(name, "VOLUME") && lo == 0 && hi == 100);
    h1_cancel_edit();
    h1_control_set(H1_ENC_SELECT, 99);
    assert(seq.cursor == 15);
    seq.write = 0;
    h1_control_set(H1_ENC_SELECT, 999);
    assert(h1_control(H1_ENC_SELECT, &lo, &hi, &name, NULL) == 240);
    assert(!strcmp(name, "TEMPO") && lo == 40 && hi == 240);
    page = PG_SEQ;
    h1_control_set(H1_ENC_SELECT, PG_FX);
    assert(h1_control(H1_ENC_SELECT, &lo, &hi, &name, NULL) == PG_FX);
    assert(!strcmp(name, "PAGE") && lo == 1 && hi == NPAGE - 1);
}

int main(void)
{
    check_policy();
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
    check_select();
    printf("panel: 2048 matching frames and LED masks, %u nested Control calls\n", polls);
}
