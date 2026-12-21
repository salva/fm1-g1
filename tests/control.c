/* Foreground input can advance while an earlier picture is still in flight. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/internal.h"

static int usb_calls;

static void usb(int on)
{
    assert(on == 1);
    usb_calls++;
}

static void tap(int button)
{
    h1_button(button, 1);
    h1_button(button, 0);
}

static void slow_panel(void)
{
    uint8_t pixels[H1_FB_BYTES];
    h1_init(44100);
    h1_control_tick(100);
    h1_frame(100);
    h1_present_begin();
    int left = h1_present_left();
    assert(left > 0);
    memcpy(pixels, h1_panel(), sizeof pixels);

    h1_control_tick(120);
    h1_button(H1_BTN_EDIT, 1);
    h1_control_tick(470);
    assert(!h1_volume_ring());
    h1_control_tick(471);
    h1_button(H1_BTN_EDIT, 0);
    assert(h1_volume_ring() == 2 && !st.hud);

    h1_button(H1_BTN_SEQ, 1);
    h1_control_tick(1022);
    assert(st.seq[0] == SEQ_STEP);
    h1_control_tick(1100);
    h1_button(H1_BTN_SEQ, 0);
    assert(st.seq[0] == SEQ_STEP && !h1_page());
    h1_control_tick(2522);
    assert(!h1_state_dirty());
    h1_control_tick(2523);
    assert(h1_state_dirty());
    assert(h1_present_left() == left && !memcmp(pixels, h1_panel(), sizeof pixels));
    h1_present(NULL);
}

static void clocks(void)
{
    h1_init(44100);
    h1_control_tick(UINT32_MAX - 500u);
    h1_button(H1_BTN_SAVE, 1);
    h1_control_tick(399);                         /* exactly 900 ms: still a tap */
    h1_frame(410);                               /* drawing cannot fire the hold */
    h1_button(H1_BTN_SAVE, 0);
    assert(h1_state_asked());
    h1_state_saved();
    h1_control_tick(500);
    h1_button(H1_BTN_SAVE, 1);
    h1_control_tick(4501);                        /* skip straight through all stages */
    h1_button(H1_BTN_SAVE, 0);
    assert(!strcmp(h1_toast_now(), "ALL RESET") && !h1_state_asked());

    h1_init(44100);                              /* portable frame-only timing */
    h1_frame(100);
    h1_button(H1_BTN_GLO, 1);
    h1_frame(651);
    h1_button(H1_BTN_GLO, 0);
    assert(st.seq[5] == 1 && !h1_page());
}

static void reboot(void)
{
    int32_t audio[256 * 2];
    H1State saved;
    h1_init(44100);
    h1_usb_host_fn(usb);
    h1_control_tick(100);
    h1_button(H1_BTN_OCTDN, 1);
    h1_button(H1_BTN_OCTUP, 1);
    h1_control_tick(1101);
    h1_frame(1101);
    h1_control_tick(1102);
    assert(usb_calls == 1 && h1_usb_host());
    h1_key(9, 1);
    tap(H1_BTN_FX);
    tap(H1_BTN_SAVE);
    assert(h1_state_asked() && h1_page());
    h1_master(600);
    h1_button(H1_BTN_EDIT, 1);
    h1_master(300);
    assert(h1_global_volume() == 600);
    h1_button(H1_BTN_PLAY, 1);
    h1_key(0, 1);
    h1_button(H1_BTN_HOME, 1);

    h1_init(44100);
    h1_control_tick(5000);
    h1_button(H1_BTN_SAVE, 0);                   /* orphan release from a previous boot */
    assert(!h1_state_asked() && !h1_state_dirty() && !h1_usb_host());
    assert(!h1_page() && !*h1_toast_now() && !h1_volume_ring());
    h1_master(100);
    assert(h1_global_volume() == -1 && !h1_volume_ring());
    h1_key(9, 1);
    h1_render(audio, 256);
    assert(h1_key_leds() & (1u << 9));

    h1_encoder(H1_ENC_PRESET, 2);
    tap(H1_BTN_EDIT);
    saved = st;
    h1_init(44100);
    h1_usb_host_fn(usb);                         /* registered before loading work */
    assert(!h1_state_load(&saved, sizeof saved));
    assert(h1_instrument() == 2 && st.hud && !h1_state_asked());
    h1_control_tick(10);
    h1_button(H1_BTN_OCTDN, 1);
    h1_button(H1_BTN_OCTUP, 1);
    h1_control_tick(1011);
    assert(usb_calls == 2 && h1_usb_host());
}

int main(void)
{
    slow_panel();
    clocks();
    reboot();
    puts("control: independent holds, frame-only timing and reboot passed");
    return 0;
}
