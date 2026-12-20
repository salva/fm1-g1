/* One take per process: delay preset algo mode velocity > stereo.f32 */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../core/internal.h"
#include "../core/h1.h"

void fx_init(f32 sr);
void fx_block(f32 *l, f32 *r, const InstParams *ip, f32 bpm);

enum { SR = 44100, BLOCK = 256 };
static double elapsed;
static unsigned peak;
static int frames;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void emit(const float *lr, int n)
{
    if (fwrite(lr, 2 * sizeof(float), n, stdout) != (size_t)n)
        exit(1);
    frames += n;
}

static void render(int count)
{
    int32_t pcm[2 * BLOCK];
    float lr[2 * BLOCK];
    while (count > 0) {
        int n = count < BLOCK ? count : BLOCK;
        double start = now();
        h1_render(pcm, n);
        elapsed += now() - start;
        unsigned voices = h1_voices_active();
        if (voices > peak) peak = voices;
        for (int i = 0; i < 2 * n; i++) lr[i] = pcm[i] / 8388608.0f;
        emit(lr, n);
        count -= n;
    }
}

static void engine(int preset, int algo, int mode, int velocity)
{
    static const int roots[] = {36, 60, 43, 67, 48, 72};
    static const int chord[] = {0, 4, 7, 11, 14, 17, 21, 24};
    int32_t discard[2 * BLOCK];
    h1_init(SR);
    h1_control_set(H1_ENC_PRESET, preset);
    h1_control_set(H1_ENC_ALGO, algo);
    InstParams *ip = &st.ip[preset];
    uint8_t *k = KNOBS(preset, algo);
    k[0] = 0;                          /* no damping or drone */
    k[1] = 100;                        /* bridge pick / full course */
    k[2] = 100;                        /* tone / bite */
    k[3] = preset == 8 && algo == 3 ? 100 : 0;
    ip->env[2] = 100;
    ip->lfo[2] = 0;
    ip->fx[0] = ip->fx[2] = mode == 2 ? 100 : 0;
    ip->fx[3] = 50;
    for (int i = 0; i < 200; i++) h1_render(discard, BLOCK);

    if (mode == 0 || mode == 3) {
        h1_midi(0x90, 60, velocity);
        render((mode == 3 ? 10 : 2) * SR);
        if (mode == 0) {
            h1_midi(0x80, 60, 0);
            render(3 * SR);
        }
    } else {
        for (int j = 0; j < 12; j++) {
            int root = roots[j % 6];
            for (int i = 0; i < 8; i++) h1_midi(0x90, root + chord[i], velocity);
            render(SR / 4);
            for (int i = 0; i < 8; i++) h1_midi(0x80, root + chord[i], 0);
        }
        render(SR);
    }
}

static void space(int mode, int db)
{
    InstParams ip = {0};
    float l[BLOCK], r[BLOCK], dry[BLOCK], lr[2 * BLOCK];
    double gain = pow(10.0, -db / 20.0);
    int total = (mode ? 5 : 30) * SR;
    ip.fx[2] = 100;
    ip.fx[3] = 50;
    fx_init(SR);
    /* Settle SPACE's smoothed feedback and wet gain before the impulse. */
    for (int i = 0; i < 200; i++) {
        float a[CTRL] = {0}, b[CTRL] = {0};
        fx_block(a, b, &ip, 120);
    }
    for (int pos = 0; pos < total; pos += BLOCK) {
        int n = total - pos < BLOCK ? total - pos : BLOCK;
        for (int i = 0; i < BLOCK; i++) {
            double t = (pos + i) / (double)SR;
            /* Mode 2: held tone at the first left comb's fundamental. */
            double hz = mode == 2 ? SR / 1116.0 : 20 + 9990 * t;
            double x = mode ? (t < 1 ? sin(6.283185307179586 * t * hz) : 0)
                            : (pos + i == 0);
            l[i] = r[i] = dry[i] = (float)(gain * x);
        }
        double start = now();
        for (int i = 0; i < n; i += CTRL) fx_block(l + i, r + i, &ip, 120);
        elapsed += now() - start;
        for (int i = 0; i < n; i++) {
            lr[2 * i] = l[i] - dry[i];
            lr[2 * i + 1] = r[i] - dry[i];
        }
        emit(lr, n);
    }
}

int main(int argc, char **argv)
{
    int a[4];
    if (argc != 5) goto usage;
    for (int i = 0; i < 4; i++) {
        char *end;
        long v = strtol(argv[i + 1], &end, 10);
        if (end == argv[i + 1] || *end || v < 0 || v > 127) goto usage;
        a[i] = (int)v;
    }
    if (a[0] == 0 && a[2] <= 2)
        space(a[2], a[3]);
    else if ((a[0] == 8 || a[0] == 12) && a[1] < 8 && a[2] <= 3 && a[3])
        engine(a[0], a[1], a[2], a[3]);
    else goto usage;
    if (fflush(stdout)) return 1;
    fprintf(stderr, "TIME %.9f %d %u\n", elapsed, frames, peak);
    return 0;
usage:
    fprintf(stderr, "usage: %s preset algo mode velocity\n", argv[0]);
    return 2;
}
