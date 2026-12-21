#include "artpath.h"

#if G1_ART_PATHS
SMALL void art_path(const int8_t *path, f32 x, f32 y, f32 ux, f32 uy, f32 vx, f32 vy, f32 width, f32 ink)
{
    /* Main-loop scratch. Cubics share endpoints: each pending right half costs three pairs. */
    enum { TOP = 6 * 6 };
    static f32 xy[2 * 64], work[TOP + 8];
    int left = path[0], closed = path[1], n = 0;
    path += 2;
    if (left < 1 || left >= 64 || width < 0 || (!width && (left < 2 || left > 7))) return;
    do {
        int kind = n ? *path++ : 1;
        f32 *p = work + TOP;
        if (kind != 1 && (kind != 3 || !width)) return;
        for (int i = 8 - 2*kind; i < 8; i += 2) {
            f32 a = path[0], b = path[1];
            path += 2;
            p[i] = x + ux*a + vx*b;
            p[i+1] = y + uy*a + vy*b;
        }
        if (kind == 3) {
            p[0] = xy[n-2];
            p[1] = xy[n-1];
        }
        for (;;) {
            if (n == 128) return;
            if (kind == 3) {
                /* Chord error <= max |B''| / 8 = 3/4 of the larger second difference. */
                int i;
                for (i = 0; i < 4; i += 2) {
                    f32 dx = p[i] - 2*p[i+2] + p[i+4];
                    f32 dy = p[i+1] - 2*p[i+3] + p[i+5];
                    if (dx*dx + dy*dy > 0.284444f) break;
                }
                if (i < 4) {
                    if (p == work) return;
                    /* Split at half; visit the left child first. */
                    for (i = 0; i < 2; i++) {
                        f32 *q = p + i;
                        f32 mid = (q[2] + q[4]) * 0.5f;
                        q[-6] = q[0];
                        q[-4] = (q[0] + q[2]) * 0.5f;
                        q[4] = (q[4] + q[6]) * 0.5f;
                        q[-2] = (q[-4] + mid) * 0.5f;
                        q[2] = (mid + q[4]) * 0.5f;
                        q[0] = (q[-2] + q[2]) * 0.5f;
                    }
                    p -= 6;
                    continue;
                }
            }
            xy[n++] = p[6];
            xy[n++] = p[7];
            if (p == work + TOP) break;
            p += 6;
        }
    } while (left--);
    if (width) g_poly(xy, n/2, closed, width, ink);
    else g_fill(xy, n/2, ink);
}
#endif
