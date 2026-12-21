/* Test the packed drawing boundaries independently of the panel decoder. */
#include <assert.h>
#include "../core/gfx.h"

/* A horizontal cord crosses a mask word, then a second one runs off the
 * bottom right. Shift the ends through all eight positions in a packed word. */
static void check_bed(void)
{
    int i, x, y;
    for (i = 0; i < 8; i++) {
        int left = 23 + i, right = 42 + i;
        for (y = 0; y < FB_H; y++)
            for (x = 0; x < FB_W; x++)
                g_set_index(x, y, (x & 1) ? 13 : 6);
        g_bed_move(left, 17);
        g_bed_to(right, 17);
        g_bed_move(228, 239);
        g_bed_to(239, 239);
        g_bed_clear();
        for (y = 0; y < FB_H; y++)
            for (x = 0; x < FB_W; x++) {
                int dx = x < left ? left - x : (x > right ? x - right : 0);
                int ex = x < 228 ? 228 - x : 0;
                int clear = dx * dx + (y - 17) * (y - 17) <= 20 ||
                            ex * ex + (239 - y) * (239 - y) <= 20;
                assert(g_index(x, y) == (clear ? 0 : (x & 1) ? 13 : 6));
            }
    }
}

/* Compare unaligned fills against the original scalar blend, including
 * white, UI colours, empty words, saturation and sub-step ink levels. */
static void check_spans(void)
{
    for (int lev = 0; lev <= 255; lev++) {
        int step = (lev * 12 + 127) / 255;
        assert(g_quant(lev) == (step ? step + 3 : 0));
        for (int mode = G_MAX; mode <= G_PAINT; mode++) {
            g_mode(mode);
            for (int start = 0; start < 8; start++) {
                int end = FB_W - ((start + lev) & 7);
                for (int x = 0; x < FB_W; x++)
                    g_set_index(x, 239, x < 64 ? 0 : (x + lev) & 15);
                g_rect(start, 239, end - start, 1, (f32)lev / 255);
                for (int x = 0; x < FB_W; x++) {
                    int idx = x < 64 ? 0 : (x + lev) & 15;
                    int old = g_expand(idx), v = mode == G_ADD ? lev + old : lev;
                    if (x >= start && x < end && (mode == G_PAINT || (v > old && old < 255)))
                        idx = g_quant(v);
                    assert(g_index(x, 239) == idx);
                }
            }
        }
    }
}

/* The horizontal word writer and vertical nibble writer must agree,
 * including partial coverage over white and the two UI colours. */
static void check_axes(void)
{
    uint8_t rows[8][FB_W];
    for (int mode = G_MAX; mode <= G_PAINT; mode++) {
        g_mode(mode);
        for (int k = 0; k < 16; k++) {
            f32 n = 3 + k / 16.0f, a = k / 15.0f;
            f32 left = k & 1 ? -5.25f : 7.375f, right = k & 2 ? 243.0f : 228.75f;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < FB_W; x++)
                    g_set_index(x, y, (x + y) & 15);
            g_line(left, n, right, n, 3.25f, a);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < FB_W; x++) {
                    rows[y][x] = g_index(x, y);
                }
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < FB_W; x++)
                    g_set_index(y, x, (x + y) & 15);
            g_line(n, right, n, left, 3.25f, a);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < FB_W; x++)
                    assert(rows[y][x] == g_index(y, x));
        }
    }
}

static void check_soft(void)
{
    /* A 3/8 beam dithers between steps 4 and 5 over steps 4 and 9.
     * The glow peaks on an odd pixel, with a 9/16 shoulder on either side. */
    static const int beam[][4] = {
        [G_MAX] = {7, 8, 12, 12}, [G_ADD] = {11, 12, 15, 15}, [G_PAINT] = {5, 6, 8, 9}
    };
    static const int glow[][5] = {
        [G_MAX] = {11, 11, 15, 11, 11}, [G_ADD] = {11, 15, 15, 15, 11}, [G_PAINT] = {11, 6, 0, 6, 11}
    };
    int mode, i;
    for (mode = G_MAX; mode <= G_PAINT; mode++) {
        g_clear();
        g_mode(mode);
        for (i = 0; i < 4; i++)
            g_set_index(20 + i, 20, i < 2 ? 7 : 12);
        g_beam(18, 20, 26, 20, 4, 4, 0.375f, 0.375f, 1);
        for (i = 0; i < 4; i++)
            assert(g_index(20 + i, 20) == beam[mode][i]);
        for (i = 0; i < 5; i++)
            g_set_index(29 + i, 20, 11);
        g_glow(31, 20, 2, 1);
        for (i = 0; i < 5; i++)
            assert(g_index(29 + i, 20) == glow[mode][i]);
    }
}

int main(void)
{
    int i, start, end;
    for (i = 4; i <= 15; i++)
        assert(g_quant(g_expand(i)) == i);

    /* A solid span must not change its neighbours, even when both ends
     * share a byte with a pixel outside the rectangle. */
    g_mode(G_PAINT);
    for (start = 0; start < 4; start++) {
        for (end = start + 1; end <= 240; end++) {
            for (i = 0; i < FB_W; i++)
                g_set_index(i, 239, 7);
            g_rect((f32)start, 239.0f, (f32)(end - start), 1.0f, 1.0f);
            for (i = 0; i < FB_W; i++)
                assert(g_index(i, 239) == (i >= start && i < end ? 15 : 7));
        }
    }

    /* Even the slowest fade eventually clears the last ink step. */
    for (i = 0; i < 12; i++)
        g_fade(255);
    for (i = 0; i < FB_W; i++)
        assert(g_index(i, 239) == 0);
    check_spans();
    check_axes();
    check_bed();
    check_soft();
    return 0;
}
