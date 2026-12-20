/* Delayed DMA model: unlike the synchronous simulator, retain a live pointer
 * until sync, including the final transfer. Exercise the device timeout path. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"

static uint32_t fm1_lcd_timeouts;
static int scr_speed, stopped, recovered, fail_at, transfers, pending;
static const uint16_t *source;
static uint16_t retained[H1_W * 20], screen[H1_W * H1_H];
static unsigned left, top, width, height;

static void lcd_blit(unsigned x, unsigned y, unsigned w, unsigned h, const uint16_t *pixels)
{
    assert(!pending && !stopped && w && h && x + w <= H1_W && y + h <= H1_H);
    assert(pixels == h1_transfer_band(transfers % 2));
    assert(w * h <= sizeof retained / sizeof *retained);
    left = x; top = y; width = w; height = h;
    source = pixels;
    memcpy(retained, source, w * h * 2);
    pending = 1;
    transfers++;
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

static void fm1_lcd_spi_off(void) { assert(pending); pending = 0; stopped = 1; }
static void fm1_lcd_hw_init(void) { assert(stopped); stopped = 0; recovered++; }
static void fm1_lcd_backlight(int on) { assert(on); }
static void scr_clock(void) { assert(scr_speed == -1); }

#include "../app/display.h"

static void frame(unsigned ms, int fail)
{
    int before = recovered;
    transfers = 0;
    fail_at = fail;
    h1_frame(ms);
    const uint8_t *drawn = h1_framebuffer();
    present_picture();
    assert(!pending && !stopped && !h1_present_left());
    assert(h1_panel() == drawn && recovered == before + !!fail);
    if (fail) {
        assert(transfers == fail);
        return;
    }
    for (unsigned i = 0; i < H1_W * H1_H; i++) {
        uint16_t v = h1_panel_palette()[h1_pixel(drawn, i)];
        assert(screen[i] == (uint16_t)((v << 8) | (v >> 8)));
    }
}

int main(void)
{
    h1_init(44100);
    memset(h1_boot_scratch(), 0x5a, H1_FB_BYTES);
    frame(16, 0);
    int full = transfers;
    assert(full == 15);
    for (int i = 1; i <= full; i++) {
        h1_present_invalidate();
        frame(32 * i, i);
        frame(32 * i + 16, 0);
        assert(transfers == full);
    }
    for (unsigned i = 32; i <= 160; i++) {
        if (!(i % 8)) h1_encoder(H1_ENC_PRESET, 1);
        frame(i * 16, 0);
    }
    puts("display: delayed DMA, timeout at every band and full recovery passed");
    return 0;
}
