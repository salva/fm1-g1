/* Delayed DMA model: unlike the synchronous simulator, retain a live pointer
 * until sync, including the final transfer. Exercise the device timeout path. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../core/internal.h"
#ifdef G1_FREERTOS
#include "scheduler.h"
static uint32_t clock_ms, completions, storage_runs;
static int frozen, tick_poll;
static void lcd_complete(void);
uint32_t plat_ms(void) { clock_ms += tick_poll; return clock_ms; }
void g1_stack_floor(uintptr_t low) { assert(low); }
void g1_storage_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (g1_wait(UINT32_MAX)) storage_runs++;
    }
}
void g1_comms_task(void *arg)
{
    (void)arg;
    for (;;) (void)g1_wait(UINT32_MAX);
}
#endif

static uint32_t fm1_lcd_timeouts;
static int scr_speed, stopped, recovered, fail_at, transfers, pending;
static const uint16_t *source;
static uint16_t retained[H1_W * H1_PRESENT_MAX_HEIGHT], screen[H1_W * H1_H];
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

static uint16_t bands[2][H1_W * H1_PRESENT_MAX_HEIGHT];
#ifdef G1_FREERTOS
#define lcd_busy pending
static int ready = 1;
#define FM1_LCD_SPI_CON (ready && transfers != fail_at ? 0x8000u : 0u)
#endif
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
    assert(pixels == bands[transfers % 2]);
    assert(bytes == width * height * 2 && bytes <= sizeof retained);
    source = pixels;
    memcpy(retained, source, bytes);
    pending = 1;
    transfers++;
#ifdef G1_FREERTOS
    if (!frozen) clock_ms++; /* force a handoff with the DMA pointer still live */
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
static void fm1_lcd_spi_off(void)
{
    assert(pending || stalled);
    if (pending) assert(!memcmp(source, retained, width * height * 2));
    pending = stalled = 0;
    stopped = 1;
}
static void fm1_lcd_hw_init(void) { assert(stopped && locked); stopped = 0; recovered++; }
static void scr_clock(void) { assert(scr_speed == -1); }

#include "../app/display.h"

#ifdef G1_FREERTOS
static struct { uint32_t draw_us, submitted; } control;
#define US(t) (t)
static struct { uint32_t last; } scan;
static uint32_t plat_ticks24(void) { return plat_ms() * 1000; }
#include "../app/rtos/render.h"

static void interrupt_art(void)
{
    int32_t audio[512];
    h1_init(44100);
    h1_control_tick(100);
    scr_speed = h1_screen();
    ready = 1;
    tick_poll = 2;
    assert(render_available());
    render_request();
    g1_pass();
    assert(picture.state == DRAWING && !render_available());
    h1_key(7, 1);
    h1_render(audio, 256);
    assert(h1_key_leds() & (1u << 7));
    h1_key(7, 0);
    h1_encoder(H1_ENC_PRESET, 3);
    h1_render(audio, 256);
    while (picture.state == DRAWING) g1_pass();
    assert(picture.state == FREE && !g1_lcd_pending());
    render_request();
    while (picture.state == DRAWING) g1_pass();
    assert(picture.state == READY && !render_available());
    publish_ready();
    assert(!render_available() && g1_lcd_pending());
    g1_pass();
    assert(render_available() && pending);
    render_request();
    g1_pass();
    assert(picture.state == DRAWING);
    render_fence();
    g1_lcd_fence();
    assert(render_available() && !pending);
    /* A settings page can lose its parameter bindings between columns. */
    h1_button(H1_BTN_FX, 1);
    h1_button(H1_BTN_FX, 0);
    assert(h1_page());
    render_request();
    g1_pass();
    assert(picture.state == DRAWING);
    h1_encoder(H1_ENC_PRESET, 1);
    h1_encoder(H1_ENC_PRESET, -1);
    while (picture.state == DRAWING) g1_pass();
    assert(picture.state == FREE && !h1_page());
    h1_button(H1_BTN_SEQ, 1);
    h1_button(H1_BTN_SEQ, 0);
    assert(h1_page() == PG_SEQ);
    render_request();
    g1_pass();
    g1_pass(); /* first column already painted */
    assert(picture.state == DRAWING);
    int mode = st.seq[0];
    h1_encoder(H1_ENC_K1, mode == SEQ_STEP ? -1 : 1);
    assert(st.seq[0] != mode);
    while (picture.state == DRAWING) g1_pass();
    assert(picture.state == FREE);
    tick_poll = 0;
}

static void lcd_complete(void)
{
    assert(g1_lcd_pending() && !h1_present_left());
    assert(!pending && !stopped && !locked && !stalled);
    completions++;
}

static void scheduled_frame(const uint8_t *drawn)
{
    uint8_t pixels[H1_FB_BYTES];
    uint16_t palette[H1_PALETTE_SIZE];
    uint32_t before = completions;
    int slices = 0;
    memcpy(pixels, drawn, sizeof pixels);
    memcpy(palette, h1_palette(), sizeof palette);
    assert(!g1_lcd_pending());
    g1_lcd_submit();
    assert(g1_lcd_pending() && !transfers && completions == before);
    while (g1_lcd_pending()) {
        g1_pass();
        if (!g1_lcd_pending()) break;
        assert(pending && !locked && !stalled && completions == before);
        assert(transfers == 1 + slices * (frozen ? 4 : 1));
        /* Control changes a live knob while SPI still owns the band. */
        int value = KNOBS_NOW(st.inst)[0] ? 0 : 127;
        h1_midi(0xb0, 20, value);
        assert(KNOBS_NOW(st.inst)[0] == (value ? 100 : 0));
        assert(!memcmp(source, retained, width * height * 2));
        assert(!memcmp(drawn, pixels, sizeof pixels));
        slices++;
        if (fail_at || fault) break; /* fence must drive recovery itself */
    }
    g1_lcd_fence();
    assert(!g1_lcd_pending() && completions == before + 1);
    assert(!memcmp(drawn, pixels, sizeof pixels));
    assert(!memcmp(h1_panel_palette(), palette, sizeof palette));
    if (!fail_at && !fault)
        assert(slices == (frozen ? (transfers + 3) / 4 : transfers));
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
    scheduled_frame(drawn);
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
    interrupt_art();
#endif
    check_art();
    h1_init(44100);
    memset(h1_boot_scratch(), 0x5a, H1_FB_BYTES);
    frame(16, 0);
    int full = transfers;
    assert(full == H1_H / H1_PRESENT_MAX_HEIGHT);
#ifdef G1_FREERTOS
    frozen = 1;
    h1_present_invalidate();
    frame(24, 0);
    assert(transfers == full);
    /* With no clock progress, stall until the BSP sync fallback for
     * the first DMA, then release the final DMA after several passes. */
    h1_present_invalidate();
    h1_frame(26);
    transfers = ready = 0;
    g1_lcd_submit();
    g1_pass();
    assert(pending && transfers == 1);
    int waits = 0;
    while (transfers == 1) {
        waits++;
        assert(waits < 100);
        g1_pass();
    }
    assert(waits > 2 && pending && g1_lcd_pending());
    frozen = 0;  /* hand off immediately after each subsequent launch */
    ready = 1;
    while (transfers < full) {
        assert(g1_lcd_pending());
        g1_pass();
    }
    frozen = 1;
    ready = 0;
    for (int i = 0; i < 3; i++) {
        g1_pass();
        assert(g1_lcd_pending() && pending && transfers == full);
    }
    ready = 1;
    g1_pass();
    assert(!pending && !g1_lcd_pending());
    frozen = 0;
    /* A direct backup frame neither yields to a ready peer nor reports
     * scheduled completion. Its last DMA must still be synchronized. */
    uint32_t before = completions;
    h1_present_invalidate();
    h1_frame(28);
    transfers = 0;
    g1_wake(G1_STORAGE);
    present_picture();
    assert(!storage_runs && completions == before && !pending && transfers == full);
    g1_pass();
    assert(storage_runs == 1);
    h1_present_invalidate();
    h1_frame(29);
    transfers = ready = 0;
    g1_lcd_submit();
    g1_pass();
    assert(pending && transfers == 1);
    const uint8_t *old = h1_panel();
    h1_while_drawing(band_poll);  /* generic polling cannot authorize overlap */
    h1_frame(30);
    h1_while_drawing(0);
    assert(!tx.full && h1_framebuffer() == old);
    h1_frame_dedicated(30, band_poll);
    assert(tx.full && transfers == 1 && h1_framebuffer() != old);
    assert(!memcmp(source, retained, width * height * 2));
    g1_pass();  /* LCD yields with a staged band; draw can submit it. */
    assert(tx.full && transfers == 1 && pending);
    ready = 1;
    band_poll();
    assert(transfers == 2);
    g1_lcd_fence();
    assert(transfers == full);
    for (unsigned i = 0; i < H1_W * H1_H; i++) {
        uint16_t v = h1_panel_palette()[h1_pixel(old, i)];
        assert(screen[i] == (uint16_t)((v << 8) | (v >> 8)));
    }
#endif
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
#ifdef G1_FREERTOS
    h1_frame(3000);
    for (int k = 0; k < 256; k++) {
        int inject = k % 17 == 0;
        if (inject) h1_present_invalidate();
        transfers = 0;
        fail_at = inject ? 2 : 0;
        int recovery_before = recovered;
        const uint8_t *panel = h1_framebuffer();
        /* Compare against what was submitted, even if a bad swap or poll
         * were to change the live panel and the DMA source together. */
        uint8_t submitted[H1_FB_BYTES];
        uint16_t colors[H1_PALETTE_SIZE];
        memcpy(submitted, panel, sizeof submitted);
        memcpy(colors, h1_palette(), sizeof colors);
        g1_lcd_submit();
        g1_pass();
        if (!(k % 16)) h1_encoder(H1_ENC_PRESET, 1);
        ready = k % 4 != 3;
        h1_frame_dedicated(3016 + k * 19, band_poll);
        assert(h1_framebuffer() != panel && h1_panel() == panel);
        g1_lcd_fence();
        assert(recovered == recovery_before + inject);
        assert(!memcmp(submitted, panel, sizeof submitted));
        assert(!memcmp(colors, h1_panel_palette(), sizeof colors));
        if (inject) continue;
        for (unsigned i = 0; i < H1_W * H1_H; i++) {
            uint16_t v = colors[h1_pixel(submitted, i)];
            assert(screen[i] == (uint16_t)((v << 8) | (v >> 8)));
        }
    }
#endif
    puts("display: delayed DMA, window and band timeouts, full recovery passed");
    return 0;
}
