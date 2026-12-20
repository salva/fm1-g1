/* The panel keeps RGB565, not indices. Rebuild it only from the queued rectangles
 * and compare it with a full conversion of the frame at enqueue time. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"
#include "../core/gfx.h"
#include "../core/internal.h"

static uint16_t shown[H1_H][H1_W], want[H1_H][H1_W], palette[16];
static const uint8_t *frames[2];
static const uint16_t *palettes[2];
static unsigned tick, slot;
static uint8_t packed[H1_FB_BYTES];

static void draw(void)
{
    slot = tick++ & 1;
    h1_frame(tick * 16);
    if (frames[slot]) {
        assert(h1_framebuffer() == frames[slot]);
        assert(h1_palette() == palettes[slot]);
    }
    frames[slot] = h1_framebuffer();
    palettes[slot] = h1_palette();
    assert(frames[slot] == g_fb && palettes[slot] == g_draw->palette);
    assert(frames[slot] != frames[!slot] && palettes[slot] != palettes[!slot]);
    assert(!((uintptr_t)frames[slot] & 3));
    if (frames[!slot]) {
        assert(!memcmp(frames[!slot], packed, sizeof packed));
        assert(!memcmp(palettes[!slot], palette, sizeof palette));
    }
}

static void check_pair(void)
{
    assert(g_previous != g_draw && (const uint8_t *)g_previous->pixels == frames[slot]);
    assert(g_previous->palette == palettes[slot]);
    assert(h1_framebuffer() == frames[slot] && h1_panel() == frames[slot]);
    assert(h1_palette() == palettes[slot] && h1_panel_palette() == palettes[slot]);
    assert(!memcmp(h1_panel(), packed, sizeof packed));
    assert(!memcmp(h1_panel_palette(), palette, sizeof palette));
}

static void queue(void)
{
    const uint8_t *fb = h1_framebuffer();
    uint16_t *bands[2];
    int i, b;
    memcpy(packed, fb, sizeof packed);
    memcpy(palette, h1_palette(), sizeof palette);
    for (i = 0; i < H1_W * H1_H; i++)
        want[i / H1_W][i % H1_W] = palette[(fb[i / 2] >> (4 * (i & 1))) & 15];
    h1_present_begin();
    check_pair();
    assert(h1_present_left() == h1_present_rects());
    for (b = 0; b < 2; b++) {
        uintptr_t start, base = (uintptr_t)g_draw->pixels;
        bands[b] = h1_transfer_band(b);
        start = (uintptr_t)bands[b];
        assert(start && !(start & 1));
        assert(start >= base && start + 4800 * sizeof(uint16_t) <= base + H1_FB_BYTES);
        for (i = 0; i < 4800; i++)
            bands[b][i] = b ? 0x5aa5 : 0xa55a;
    }
    for (i = 0; i < 4800; i++)
        assert(bands[0][i] == 0xa55a && bands[1][i] == 0x5aa5);
    check_pair();
}

static void drain(void)
{
    const uint8_t *panel = h1_panel();
    int x, y, w, h, i, j, n = 0;
    uint32_t pixels = 0;
    uint8_t dirty[H1_H / 8][H1_W / 8] = {{0}};
    int total = h1_present_rects();
    uint32_t cost = h1_present_bytes();
    const uint16_t *frozen = h1_panel_palette();
    assert(!memcmp(frozen, palette, sizeof palette));
    for (j = 0; j < H1_H; j++)
        for (i = 0; i < H1_W; i++)
            if (shown[j][i] != want[j][i])
                dirty[j / 8][i / 8] = 1;
    while (h1_present_next(&x, &y, &w, &h)) {
        assert(x >= 0 && w > 0 && x + w <= H1_W && !(x % 8) && !(w % 8));
        assert(y >= 0 && (h == 8 || h == 16) && y + h <= H1_H && !(y % 8));
        for (j = y; j < y + h; j += 8)
            for (i = x; i < x + w; i += 8) {
                assert(dirty[j / 8][i / 8]);
                dirty[j / 8][i / 8] = 0;
            }
        for (j = y; j < y + h; j++)
            for (i = x; i < x + w; i += 2) {
                int pair = panel[j * H1_FB_STRIDE + i / 2];
                shown[j][i] = frozen[pair & 15];
                shown[j][i + 1] = frozen[pair >> 4];
            }
        pixels += w * h;
        n++;
        assert(h1_present_left() == total - n);
    }
    assert(n == total && n == h1_present_rects() && !h1_present_left());
    assert(cost == pixels * 2 + n * 200u && cost == h1_present_bytes());
    assert(!memcmp(shown, want, sizeof shown));
    check_pair();
    assert(h1_present(NULL) == 0);
    assert(!h1_present_rects() && !h1_present_bytes() && !h1_present_left());
    check_pair();
}

static void ramp(void)
{
    int x, y;
    for (y = 0; y < H1_H; y++)
        for (x = 0; x < H1_W; x++)
            g_set_index(x, y, (x + y) & 15);
}

static void two_pixels(int index)
{
    draw();
    g_clear();
    g_set_index(239, 239, H1_PAL_GREEN);
    g_set_index(3, 0, index);
    queue();
}

static void full_cost(void)
{
    assert(h1_present_rects() == H1_H / 16);
    assert(h1_present_bytes() == H1_W * H1_H * 2 + H1_H / 16 * 200);
}

static unsigned random_value(void)
{
    static uint32_t state = 0x12345678;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static void patterns(void)
{
    int x, y, i, n;
    draw();
    g_clear();
    queue();
    drain();
    for (i = 0; i < 64; i++) {
        draw();
        g_clear();
        g_set_index(232 + i % 8, 232 + i / 8, H1_PAL_WHITE);
        queue();
        assert(h1_present_rects() == 1 && h1_present_bytes() == 328);
        drain();
    }
    /* Each phase starts from black so only half of the 900 tiles change. */
    for (i = 0; i < 2; i++) {
        draw();
        g_clear();
        queue();
        drain();
        draw();
        g_clear();
        for (y = 0; y < H1_H / 8; y++)
            for (x = 0; x < H1_W / 8; x++)
                if (((x + y) & 1) == i)
                    g_set_index(x * 8 + 7, y * 8, H1_PAL_WHITE);
        queue();
        assert(h1_present_rects() == 450 && h1_present_bytes() == 450 * 328);
        drain();
    }
    draw();
    g_clear();
    queue();
    drain();
    memset(shown, 0xff, sizeof shown);           /* panel lost its contents, scene unchanged */
    h1_present_invalidate();
    draw();
    g_clear();
    queue();
    full_cost();
    drain();
    draw();
    for (y = 0; y < H1_H; y++)
        for (x = 0; x < H1_W; x++)
            g_set_index(x, y, H1_PAL_WHITE);
    queue();
    full_cost();
    drain();
    for (n = 0; n < 128; n++) {
        int count = 1 + random_value() % 80;
        draw();
        g_clear();
        for (i = 0; i < count; i++) {
            x = random_value() % H1_W;
            y = random_value() % H1_H;
            g_set_index(x, y, 1 + random_value() % 15);
        }
        queue();
        if (n)
            assert(h1_present_bytes() < H1_W * H1_H * 2);
        drain();
    }
}

int main(void)
{
    int i;
    const uint8_t *fb;
    assert(H1_FB_BYTES == 28800 && H1_PALETTE_SIZE == 16);
    h1_init(48000);
    h1_set_ink(h1_instrument(), 0, 255, 0);
    draw();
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
    full_cost();
    drain();
    draw();
    ramp();
    g_set_index(15, 0, 3);                      /* same RGB565 as full green ink */
    queue();
    assert(!h1_present_rects());
    drain();
    draw();
    ramp();
    queue();
    assert(!h1_present_rects());
    drain();
    h1_set_ink(h1_instrument(), 0, 0, 255);
    draw();
    ramp();                                     /* same indices, different RGB565 */
    queue();
    assert(palette[3] == 0x07e0 && palette[15] == 0x001f);
    full_cost();
    drain();
    /* A palette-only edit must update just the single coloured tile, not
     * the black background or a system-colour pixel on another row. */
    two_pixels(15);
    drain();
    h1_set_ink(h1_instrument(), 0, 255, 0);
    two_pixels(15);
    assert(h1_present_rects() == 1 && h1_present_bytes() == 328);
    drain();
    /* Switching to a system alias costs no transfer. A later change of
     * instrument ink must not recolour that pixel or leave a stale index. */
    two_pixels(H1_PAL_GREEN);
    assert(!h1_present_rects());
    drain();
    h1_set_ink(h1_instrument(), 255, 0, 0);
    two_pixels(H1_PAL_GREEN);
    assert(!h1_present_rects());
    drain();
    /* Different indices and palettes, same visible green. */
    h1_set_ink(h1_instrument(), 0, 255, 0);
    two_pixels(15);
    assert(!h1_present_rects());
    drain();
    /* A brightness edit changes the system-only tile too. */
    st.glo[3] = 50;
    two_pixels(15);
    assert(h1_present_rects() == 2 && palette[H1_PAL_GREEN] == (32u << 5));
    drain();
    st.glo[3] = 100;
    patterns();
    for (i = 7; i < 30; i++) {
        if (!(i % 5))
            h1_encoder(H1_ENC_SELECT, 1);
        draw();
        queue();
        drain();
    }
    puts("packed: nibble order, palette, dirty tiles and panel reconstruction passed");
    return 0;
}
