/* cc -Icore -DG1_FORTH=1 core/artpath.c tests/artpath.c -o build/test-artpath */
#include "artpath.h"
#include <assert.h>
#include <string.h>

static f32 points[128], width, ink;
static int count, closed, calls;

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
    return 0;
}
