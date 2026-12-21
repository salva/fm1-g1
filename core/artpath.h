#pragma once
#include "internal.h"

#ifndef G1_ART_PATHS
#define G1_ART_PATHS G1_FORTH
#endif

#if G1_ART_PATHS
/* Shared foreground scratch: contour joins and asset flattening never nest. */
typedef struct { f32 x, y; } ArtPoint;
typedef union { ArtPoint points[64]; f32 xy[128]; } ArtPathScratch;
extern ArtPathScratch art_scratch;
void art_join(ArtPoint a, ArtPoint knot, ArtPoint b, f32 width, f32 ink);
void art_spline(const f32 *xy, int n, f32 width, f32 ink);
void art_half_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, f32 width, f32 ink);
/* Trusted artwork: segment count, closed, start pair, then 1 + endpoint or
 * 3 + two controls and endpoint. Absolute pairs (a,b) map to origin + a*u + b*v.
 * Width zero fills a convex line path (3..8 points); strokes allow 64 flattened points. */
void art_path(const int8_t *path, f32 x, f32 y, f32 ux, f32 uy, f32 vx, f32 vy, f32 width, f32 ink);
#endif
