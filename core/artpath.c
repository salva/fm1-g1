#include "artpath.h"

#if G1_ART_PATHS
ArtPathScratch art_scratch;

/* Two quarter circles. 58/105 approximates 4/3*tan(pi/8) in signed bytes. */
SMALL void art_half_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, f32 width, f32 ink)
{
    static const int8_t arc[] = {2,0, 105,0,
        3, 105,58, 58,105, 0,105,
        3, -58,105, -105,58, -105,0};
    art_path(arc, cx, cy, rx/105, 0, 0, ry/105, width, ink);
}

/* Short spans only. Cubic controls (a + 2*knot)/3 and (b + 2*knot)/3
 * give a uniform quadratic B-spline span between edge midpoints.
 * Sample at half time; omit that vertex on nearly straight spans. */
SMALL void art_join(ArtPoint a, ArtPoint knot, ArtPoint b, f32 width, f32 ink)
{
    f32 dx = b.x-a.x, dy = b.y-a.y;
    f32 area = dx*(knot.y-a.y) - dy*(knot.x-a.x);
    /* Perpendicular midpoint error <= 0.30 px, regardless of spacing. */
    if (area*area <= 0.36f*(dx*dx + dy*dy)) {
        g_line(a.x, a.y, b.x, b.y, width, ink);
    } else {
        f32 xy[] = {a.x, a.y, (a.x + 2*knot.x + b.x)*0.25f,
                    (a.y + 2*knot.y + b.y)*0.25f, b.x, b.y};
        g_poly(xy, 3, 0, width, ink);
    }
}

/* Open chain with fixed endpoints (wave edges and string anchors). */
SMALL void art_spline(const f32 *xy, int n, f32 w, f32 a)
{
    if (n < 2) return;
    if (n == 2) {
        g_line(xy[0], xy[1], xy[2], xy[3], w, a);
        return;
    }
    ArtPoint prev = {xy[0], xy[1]};
    for (int i = 1; i < n-1; i++) {
        ArtPoint knot = {xy[2*i], xy[2*i+1]};
        ArtPoint next = {xy[2*i+2], xy[2*i+3]};
        if (i < n-2) {
            next.x = (knot.x + next.x)*0.5f;
            next.y = (knot.y + next.y)*0.5f;
        }
        art_join(prev, knot, next, w, a);
        prev = next;
    }
}

SMALL void art_path(const int8_t *path, f32 x, f32 y, f32 ux, f32 uy, f32 vx, f32 vy, f32 width, f32 ink)
{
    /* Main-loop scratch. Cubics share endpoints: each pending right half costs three pairs. */
    enum { TOP = 6 * 6 };
    static f32 work[TOP + 8];
    f32 *xy = art_scratch.xy;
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
