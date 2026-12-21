/* cc -Icore -DG1_FORTH=1 core/artpath.c tests/artpath.c -o build/test-artpath */
#include "artpath.h"
#include "forth/paths.inc"
#include <assert.h>
#include <string.h>

static f32 points[128], width, ink;
static int count, closed, calls;

void g_line(f32 x, f32 y, f32 u, f32 v, f32 w, f32 a)
{
    g_poly((f32[]){x, y, u, v}, 2, 0, w, a);
}

void g_poly(const f32 *xy, int n, int loop, f32 w, f32 a)
{
    assert(n >= 2 && n <= 64);
    memcpy(points, xy, 2*n*sizeof(f32));
    count = n;
    closed = loop;
    width = w;
    ink = a;
    calls++;
}

void g_fill(const f32 *xy, int n, f32 a)
{
    assert(n >= 3 && n <= 8);
    g_poly(xy, n, -1, 0, a);
}

int main(void)
{
    art_join((ArtPoint){0,0}, (ArtPoint){3,4}, (ArtPoint){6,0}, 1, 1);
    assert(count == 3 && points[2] == 3 && points[3] == 2);
    art_join((ArtPoint){0,0}, (ArtPoint){1,0}, (ArtPoint){6,0}, 1, 1);
    assert(count == 2 && points[2] == 6);
    const f32 string[] = {2,3, 10,7, 18,3, 26,7};
    calls = 0;
    art_spline(string, 1, 1, 1);
    assert(!calls);
    art_spline(string, 2, 1, 1);
    assert(calls == 1 && count == 2 && !memcmp(points, string, 4*sizeof(f32)));
    art_spline(string, 4, 1, 1);
    assert(calls == 3 && points[0] == 14 && points[1] == 5);
    assert(points[2*count-2] == 26 && points[2*count-1] == 7);
    calls = 0;
    art_half_ellipse(120, 80, 120, 30, 2, 1);
    assert(calls == 1 && count > 3 && !closed);
    assert(points[0] == 240 && points[1] == 80);
    assert(points[count-1] == 120 && points[count] == 110);
    assert(absf(points[2*count-2]) < 0.0001f && points[2*count-1] == 80);
    calls = 0;
    const int8_t tri[] = {2,1, -2,3, 1,4,0, 1,0,-1};
    const int8_t arch[] = {1,0, 0,0, 3,0,16, 16,16, 16,0};
    int8_t lines[4 + 64*3] = {63,0, 0,0};
    art_path(tri, 10,20, -2,1, 1,3, 1.5f,0.75f);
    assert(calls == 1 && count == 3 && closed == 1 && width == 1.5f && ink == 0.75f);
    assert(points[0] == 17 && points[1] == 27 && points[2] == 2 && points[3] == 24);
    assert(points[4] == 9 && points[5] == 17);
    art_path(tri, 0,0, 1,0, 0,1, 0,0.5f);
    assert(calls == 2 && closed == -1 && count == 3 && ink == 0.5f);

    art_path(arch, 0,0, 1,0, 0,-1, 1,1);
    assert(calls == 3 && !closed && count > 2 && count % 2);
    assert(points[count-1] == 8 && points[count] == -12);
    assert(points[2*count-2] == 16 && points[2*count-1] == 0);
    for (int i = 2; i < 2*count; i += 2) assert(points[i] > points[i-2]);
    art_path(arch, 0,0, 0.015625f,0, 0,0.015625f, 1,1);
    assert(calls == 4 && count == 2);

    for (int i = 0; i < 64; i++) {
        lines[4+3*i] = 1;
        lines[5+3*i] = i+1;
    }
    art_path(lines, 0,0, 1,0, 0,1, 1,1);
    assert(calls == 5 && count == 64 && points[126] == 63);
    lines[0] = 64;
    art_path(lines, 0,0, 1,0, 0,1, 1,1);
    art_path(arch, 0,0, 80,0, 0,80, 1,1);
    art_path(arch, 0,0, 1000,0, 0,1000, 1,1);
    art_path((const int8_t[]){2,1, 0,0, 3,1,0, 2,0, 3,0, 1,0,3}, 0,0, 1,0, 0,1, 0,1);
    lines[0] = 8;
    art_path(lines, 0,0, 1,0, 0,1, 0,1);
    lines[0] = 1;
    art_path(lines, 0,0, 1,0, 0,1, 0,1);
    assert(calls == 5);
    /* A whole-frame similarity score could miss a dropped small motif.
     * Exercise both orientations and the actual production scales. */
    for (int dir = -1; dir <= 1; dir += 2) {
        int before = calls;
        art_path(shell_path, 120,208, dir*0.125f,0, 0,0.125f, 1.8f,1);
        assert(calls == before+1 && count >= 20 && !closed);
        assert(points[0] == 120-dir*11 && points[1] == 208);
        assert(points[2*count-2] == 120+dir*0.625f && points[2*count-1] == 209.875f);
        art_path(leaf_path, 11,88, 0,0.08f, -dir*0.08f,0, 0,1);
        assert(calls == before+2 && count == 4 && closed == -1);
    }
    art_path(quill_path, 0,0, 0.25f,0, 0,0.25f, 1.3f,1);
    assert(calls == 10 && count >= 3 && !closed);
    assert(points[2*count-2] == 30 && points[2*count-1] == -22);
    art_path(frame_path, 20,20, 60,0, 0,60, 2.2f,1);
    assert(calls == 11 && count == 4 && closed == 1);
    return 0;
}
