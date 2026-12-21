/* Delayed DMA model: unlike the synchronous simulator, retain a live pointer
 * until sync, including the final transfer. Exercise the device timeout path. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../core/internal.h"
#ifdef G1_FREERTOS
#include "scheduler.h"
static uint32_t clock_ms, slices;
uint32_t plat_ms(void) { return clock_ms; }
void g1_stack_floor(uintptr_t low) { assert(low); }
#endif

static uint32_t fm1_lcd_timeouts;
static int scr_speed, stopped, recovered, fail_at, transfers, pending;
static const uint16_t *source;
static uint16_t retained[H1_W * 20], screen[H1_W * H1_H];
static unsigned left, top, width, height;
static uint8_t lcd_small[4], command;
static int locked, phase, fault, stalled;

static void window_phase(void)
{
    assert(!pending && !stalled && !stopped);
    if (++phase == fault) {
        stalled = 1;
        fm1_lcd_timeouts++;
    }
}

static void lcd_cmd(uint8_t cmd)
{
    window_phase();
    command = cmd;
}

static void lcd_data(const void *pixels, uint32_t bytes)
{
    if (pixels == lcd_small) {
        assert(bytes == 4 && !lcd_small[0] && !lcd_small[2]);
        unsigned start = lcd_small[1], length = lcd_small[3] + 1 - start;
        if (command == 0x2a) { left = start; width = length; }
        else { assert(command == 0x2b); top = start; height = length; }
        window_phase();
        return;
    }
    assert(!pending && !stopped && !stalled && command == 0x2c);
    assert(width && height && left + width <= H1_W && top + height <= H1_H);
    assert(pixels == h1_transfer_band(transfers % 2));
    assert(bytes == width * height * 2 && bytes <= sizeof retained);
    source = pixels;
    memcpy(retained, source, bytes);
    pending = 1;
    transfers++;
#ifdef G1_FREERTOS
    clock_ms++; /* force a control handoff with the DMA pointer still live */
#endif
}

static void lcd_sync(void)
{
    if (!pending) return;
    assert(!memcmp(source, retained, width * height * 2));
    if (transfers == fail_at) {
        fm1_lcd_timeouts++;
        return;  /* no proof of completion until SPI is disabled */
    }
    for (unsigned y = 0; y < height; y++)
        memcpy(screen + (top + y) * H1_W + left, source + y * width, width * 2);
    pending = 0;
}

static uint32_t plat_lock(void) { assert(!locked); locked = 1; return 42; }
static void plat_unlock(uint32_t f) { assert(locked && f == 42); locked = 0; }
static void fm1_lcd_spi_off(void) { assert(pending || stalled); pending = stalled = 0; stopped = 1; }
static void fm1_lcd_hw_init(void) { assert(stopped && locked); stopped = 0; recovered++; }
static void scr_clock(void) { assert(scr_speed == -1); }

#include "../app/display.h"

#ifdef G1_FREERTOS
void g1_lcd_frame(void) { present_picture(); }
void g1_midi_slice(void)
{
    assert(pending && !locked && !stalled);
    assert(!memcmp(source, retained, width * height * 2));
    slices++;
}
#endif

static void frame(unsigned ms, int fail)
{
    int before = recovered;
    transfers = 0;
    fail_at = fail;
    h1_frame(ms);
    const uint8_t *drawn = h1_framebuffer();
    Art saved;
    memcpy(&saved, &g_art, sizeof saved);
#ifdef G1_FREERTOS
    slices = 0;
    g1_send_frame();
    assert(slices == (unsigned)transfers);
    app_loop();
#else
    present_picture();
#endif
    assert(!memcmp(&saved, &g_art, sizeof saved));
    assert(!pending && !stopped && !locked && !stalled && !h1_present_left());
    assert(h1_panel() == drawn && recovered == before + !!(fail || fault));
    if (fault) {
        assert(phase == fault && transfers == 1);
        return;
    }
    if (fail) {
        assert(transfers == fail);
        return;
    }
    for (unsigned i = 0; i < H1_W * H1_H; i++) {
        uint16_t v = h1_panel_palette()[h1_pixel(drawn, i)];
        assert(screen[i] == (uint16_t)((v << 8) | (v >> 8)));
    }
}

static int polls, nested;
static void recursive_poll(void)
{
    if (++polls == 1) {
        h1_frame(999);
        nested = polls - 1;
    }
}

static void check_art(void)
{
    enum { URCHIN = 7 };
    uint8_t *bytes = (uint8_t *)&g_art;
    uint32_t size;
    memset(&g_art, 0xff, sizeof g_art);
    h1_init(44100);
    h1_while_drawing(recursive_poll);
    h1_frame(16);
    h1_while_drawing(NULL);
    assert(polls && !nested && !bytes[sizeof g_art - 1]);

    h1_encoder(H1_ENC_PRESET, URCHIN - h1_instrument());
    h1_frame(32);
    assert(g_art.urchin.cs_tab[0][0] > 0.99f);
    /* A hidden round trip must restart A, not resume its stale table. */
    g_art.urchin.cs_tab[0][0] = 0.25f;
    opt[OPT_ANIM] = 1;
    h1_encoder(H1_ENC_PRESET, 1);
    h1_frame(48);
    h1_encoder(H1_ENC_PRESET, -1);
    h1_frame(64);
    assert(g_art.urchin.cs_tab[0][0] == 0.25f);
    opt[OPT_ANIM] = 0;
    h1_frame(80);
    assert(g_art.urchin.cs_tab[0][0] > 0.99f);
    g_art.urchin.cs_tab[0][0] = 0.5f;
    h1_frame(96);
    assert(g_art.urchin.cs_tab[0][0] == 0.5f);

    const void *state = h1_state(&size);
    uint8_t saved[sizeof st];
    assert(size == sizeof saved);
    memcpy(saved, state, size);
    h1_init(44100);
    assert(!h1_state_load(saved, size));
    memset(&g_art, 0xff, sizeof g_art);
    h1_button(H1_BTN_FX, 1);
    h1_button(H1_BTN_FX, 0);
    h1_frame(112);
    assert(bytes[0] == 0xff);
    h1_button(H1_BTN_HOME, 1);
    h1_button(H1_BTN_HOME, 0);
    h1_frame(128);
    assert(h1_instrument() == URCHIN && g_art.urchin.cs_tab[0][0] > 0.99f);
}

int main(void)
{
#ifdef G1_FREERTOS
    app_boot();
#endif
    check_art();
    h1_init(44100);
    memset(h1_boot_scratch(), 0x5a, H1_FB_BYTES);
    frame(16, 0);
    int full = transfers;
    assert(full == 15);
    for (int i = 1; i <= full; i++) {
        h1_encoder(H1_ENC_PRESET, 1);
        h1_present_invalidate();
        frame(32 * i, i);
        frame(32 * i + 16, 0);
        assert(transfers == full);
    }
    for (unsigned i = 32; i <= 160; i++) {
        if (!(i % 8)) h1_encoder(H1_ENC_PRESET, 1);
        frame(i * 16, 0);
    }
    for (int i = 6; i <= 10; i++) {
        h1_present_invalidate();
        phase = 0;
        fault = i;  /* every setup phase of the second rectangle */
        frame(2600 + 32 * i, 0);
        fault = 0;
        frame(2616 + 32 * i, 0);
        assert(transfers == full);
    }
    puts("display: delayed DMA, window and band timeouts, full recovery passed");
    return 0;
}
