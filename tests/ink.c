/* Test the packed drawing boundaries independently of the panel decoder. */
#include <assert.h>
#include "../core/gfx.h"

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
    return 0;
}
