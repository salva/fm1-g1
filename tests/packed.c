/* The panel keeps RGB565, not indices. Rebuild it only from the queued rectangles
 * and compare it with a full conversion of the frame at enqueue time. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/gfx.h"
#include "../core/internal.h"

static uint16_t shown[H1_H][H1_W], want[H1_H][H1_W], palette[16];

static void queue(void)
{
    const uint8_t *fb = h1_framebuffer();
    int i;
    memcpy(palette, h1_palette(), sizeof palette);
    for (i = 0; i < H1_W * H1_H; i++)
        want[i / H1_W][i % H1_W] = palette[(fb[i / 2] >> (4 * (i & 1))) & 15];
    h1_present_begin();
    assert(!memcmp(h1_panel(), fb, H1_FB_BYTES));
    assert(h1_panel() != fb && h1_present_left() == h1_present_rects());
}

static void drain(void)
{
    const uint8_t *panel = h1_panel();
    int x, y, w, h, i, j, n = 0;
    uint32_t pixels = 0;
    const uint16_t *frozen = h1_panel_palette();
    assert(!memcmp(frozen, palette, sizeof palette));
    while (h1_present_next(&x, &y, &w, &h)) {
        assert(x >= 0 && w > 0 && x + w <= H1_W && !(x % 8) && !(w % 8));
        assert(y >= 0 && h > 0 && h <= 20 && y + h <= H1_H);
        for (j = y; j < y + h; j++)
            for (i = x; i < x + w; i += 2) {
                int pair = panel[j * H1_FB_STRIDE + i / 2];
                shown[j][i] = frozen[pair & 15];
                shown[j][i + 1] = frozen[pair >> 4];
            }
        pixels += w * h;
        n++;
        assert(h1_present_left() == h1_present_rects() - n);
    }
    assert(n == h1_present_rects());
    assert(h1_present_bytes() == pixels * 2 + n * 200u);
    assert(!memcmp(shown, want, sizeof shown));
}

static void ramp(void)
{
    int x, y;
    for (y = 0; y < H1_H; y++)
        for (x = 0; x < H1_W; x++)
            g_set_index(x, y, (x + y) & 15);
}

int main(void)
{
    int i;
    const uint8_t *fb;
    assert(H1_FB_BYTES == 28800 && sizeof g_fb_w == H1_FB_BYTES && H1_PALETTE_SIZE == 16);
    h1_init(48000);
    h1_set_ink(h1_instrument(), 0, 255, 0);
    h1_frame(16);
    fb = h1_framebuffer();
    for (i = 0; i <= 255; i++) {
        int step = (i * 12 + 127) / 255;
        g_set(i % H1_W, i / H1_W, i);
        assert(g_index(i % H1_W, i / H1_W) == (step ? step + 3 : 0));
        assert(g_get(i % H1_W, i / H1_W) == (step * 255 + 6) / 12);
    }
    ramp();
    assert(fb[0] == 0x10 && fb[7] == 0xfe && fb[120] == 0x21 && fb[28799] == 0xed);
    queue();
    assert(palette[0] == 0 && palette[1] == 0xffff && palette[2] == 0xf800 && palette[3] == 0x07e0);
    for (i = 4; i < 16; i++) {
        assert(!(palette[i] & ~0x07e0));
        assert(palette[i] > (i == 4 ? 0 : palette[i - 1]));
    }
    assert(palette[15] == palette[3]);
    g_clear();                                  /* drawing ahead must not alter queued pixels */
    drain();
    ramp();
    g_set_index(15, 0, 3);                      /* same RGB565 as full green ink */
    assert(h1_present(NULL) == 0 && h1_present_rects() == 0);
    for (i = 0; i < 8; i++) {                   /* each nibble of the last tile, alone */
        g_set_index(232 + i, 239, 1);
        queue();
        assert(h1_present_rects() == 1 && h1_present_bytes() == 216);
        drain();
    }
    ramp();
    queue();
    h1_set_ink(h1_instrument(), 0, 0, 255);
    h1_frame(32);
    drain();
    ramp();                                     /* same indices, different RGB565 */
    queue();
    assert(palette[3] == 0x07e0 && palette[15] == 0x001f);
    drain();
    assert(h1_present(NULL) == 0);
    /* A palette-only edit must update just the single coloured tile, not
     * the black background or a system-colour pixel on another row. */
    g_clear();
    g_set_index(239, 239, H1_PAL_GREEN);
    g_set_index(3, 0, 15);
    queue();
    drain();
    h1_set_ink(h1_instrument(), 0, 255, 0);
    h1_frame(48);
    g_clear();
    g_set_index(239, 239, H1_PAL_GREEN);
    g_set_index(3, 0, 15);
    queue();
    assert(h1_present_rects() == 1 && h1_present_bytes() == 216);
    drain();
    /* Switching to a system alias costs no transfer. A later change of
     * instrument ink must not recolour that pixel or leave a stale index. */
    g_set_index(3, 0, H1_PAL_GREEN);
    queue();
    assert(!h1_present_rects());
    drain();
    h1_set_ink(h1_instrument(), 255, 0, 0);
    h1_frame(64);
    g_clear();
    g_set_index(239, 239, H1_PAL_GREEN);
    g_set_index(3, 0, H1_PAL_GREEN);
    queue();
    assert(!h1_present_rects());
    drain();
    /* Different indices and palettes, same visible green. */
    h1_set_ink(h1_instrument(), 0, 255, 0);
    h1_frame(80);
    g_clear();
    g_set_index(239, 239, H1_PAL_GREEN);
    g_set_index(3, 0, 15);
    queue();
    assert(!h1_present_rects());
    drain();
    /* A brightness edit changes the system-only tile too. */
    st.glo[3] = 50;
    h1_frame(96);
    g_clear();
    g_set_index(239, 239, H1_PAL_GREEN);
    g_set_index(3, 0, 15);
    queue();
    assert(h1_present_rects() == 2 && palette[H1_PAL_GREEN] == (32u << 5));
    drain();
    st.glo[3] = 100;
    for (i = 7; i < 30; i++) {
        if (!(i % 5))
            h1_encoder(H1_ENC_SELECT, 1);
        h1_frame(i * 16);
        queue();
        drain();
    }
    puts("packed: nibble order, palette, dirty tiles and panel reconstruction passed");
    return 0;
}
