/* h1 - graphics: 8-bit intensity (0 = the bezel's black, 255 = full ink) on a packed 4-bit framebuffer and
 * anti-aliased vector primitives. One ink colour per instrument is applied by a palette when
 * the frame is presented, so the art is drawn once, in shades.
 *
 * Pixel centres are at integer coordinates. Everything clips to the screen, and shapes that run
 * off the edge are fine: the black around the panel is part of the picture. */
#pragma once
#include "h1.h"
#include "mathx.h"

#define FB_W H1_W
#define FB_H H1_H
#define G_BAND_ROWS 20

enum { G_MAX, G_ADD, G_PAINT };   /* MAX: line art (crossings don't blow out); PAINT: alpha over (a = 0 erases) */

/* Once its pixels are no longer needed, a frame can lend their storage to two
 * RGB565 transfer bands. Keep both frames word-aligned for g_clear on the FM-1. */
typedef struct __attribute__((packed, aligned(4))) {
    __extension__ union {
        uint32_t pixels[H1_FB_BYTES / sizeof(uint32_t)];
        uint16_t bands[2][FB_W * G_BAND_ROWS];
    };
    uint16_t palette[H1_PALETTE_SIZE];
} GFrame;

extern GFrame g_frames[2];
extern GFrame *g_draw, *g_previous;
#define g_fb_w (g_draw->pixels)
#define g_fb ((uint8_t *)g_fb_w)

/* Twelve equal steps above black. White (1) and system colours (2,3) are
 * raw indices only; the latter count as black for intensity operations. */
static inline int g_quant(int intensity)
{
    int step = (iclamp(intensity, 0, 255) * 12 + 127) / 255;
    return step ? step + 3 : 0;
}

static inline int g_expand(int idx)
{
    if (idx < 4)
        return idx == 1 ? 255 : 0;
    return ((imin(idx, 15) - 3) * 85 + 2) >> 2;
}

/* Linear pixel offsets for already clipped runs. Even pixels come first, low nibble. */
static inline int g_index_at(unsigned pos)
{
    return (g_fb[pos >> 1] >> ((pos & 1) * 4)) & 15;
}

static inline void g_store_index(uint8_t *fb, unsigned pos, int idx)
{
    uint8_t *p = &fb[pos >> 1];
    int shift = (pos & 1) * 4;
    *p = (uint8_t)((*p & ~(15 << shift)) | ((idx & 15) << shift));
}

static inline void g_set_index_at(unsigned pos, int idx) { g_store_index(g_fb, pos, idx); }

static inline int g_index(int x, int y)
{
    return (unsigned)x < FB_W && (unsigned)y < FB_H ? g_index_at(y * FB_W + x) : 0;
}

static inline void g_set_index(int x, int y, int idx)
{
    if ((unsigned)x < FB_W && (unsigned)y < FB_H)
        g_set_index_at(y * FB_W + x, idx);
}

static inline int g_get(int x, int y) { return g_expand(g_index(x, y)); }
static inline void g_set(int x, int y, int intensity) { g_set_index(x, y, g_quant(intensity)); }

/* Called at the start of every primitive when set: the port's chance to do a little of something else
 * (send the last frame's pixels) while a frame is drawn. A long loop that draws nothing can call G_POLL() too. */
extern void (*g_poll_fn)(void);
#define G_POLL() do { if (g_poll_fn) g_poll_fn(); } while (0)

void g_clear(void);
void g_fade(int mul256);                                   /* every pixel * mul/256: trails */
void g_mode(int mode);
void g_dim(f32 k);                                         /* global multiplier on every later alpha (0..1) */
void g_origin(f32 ox, f32 oy);                             /* added to every coordinate */

void g_line(f32 x0, f32 y0, f32 x1, f32 y1, f32 w, f32 a); /* round caps; w = stroke width */
void g_disc(f32 cx, f32 cy, f32 r, f32 a);
void g_ring(f32 cx, f32 cy, f32 r, f32 w, f32 a);
void g_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, f32 w, f32 a);   /* w <= 0: filled */
void g_rect(f32 x, f32 y, f32 w, f32 h, f32 a);            /* filled, x,y = top-left edge */
void g_poly(const f32 *xy, int n, int closed, f32 w, f32 a);
void g_fill(const f32 *xy, int n, f32 a);                  /* a filled convex polygon, either winding */
void g_vspan(int x, f32 y0, f32 y1, f32 a);                /* one column of pixels from y0 to y1 (edges), soft ends */
void g_fillv(const f32 *xy, int n, f32 ya, f32 a, f32 yb, f32 b);   /* g_fill, the ink running from a at row ya to b at row yb */
/* Soft things, dithered. In PAINT mode they darken what is under them instead (a = how much). */
void g_glow(f32 cx, f32 cy, f32 r, f32 a);                 /* a round light: a at the middle, nothing at r */
void g_beam(f32 x0, f32 y0, f32 x1, f32 y1, f32 w0, f32 w1, f32 a0, f32 a1, f32 soft);
                                                           /* a stroke whose width and ink run from w0, a0 to w1, a1.
                                                            * soft 0: a crisp edge. 1: brightest on its axis, nothing at its edge */
void g_arc(f32 cx, f32 cy, f32 r, f32 t0, f32 t1, f32 w, f32 a);   /* angles in turns, 0 = east, clockwise on screen */

void g_comet(f32 x, f32 y, f32 r, f32 dx, f32 dy, f32 len, f32 curl, f32 a, f32 t, f32 seed);
                                                           /* head at x, y, r across; tails along the unit vector dx, dy */

/* A bed: the path of a stroke 9 wide with no ink, cleared out of the picture in one go (g_bed_clear).
 * For a cord that passes in front of what is already drawn. */
void g_bed_move(f32 x, f32 y);
void g_bed_to(f32 x, f32 y);
void g_bed_clear(void);

/* stroke font: capitals, digits, a few signs. size = cap height in pixels. */
f32 g_text_w(const char *s, f32 size);
f32 g_text(f32 x, f32 y, const char *s, f32 size, f32 w, f32 a, int align);   /* y = top of caps; align 0 left, 1 centre, 2 right */
