/* Reference and optional host-only compression experiment. After running
 * tests/run_tests.sh use build/sine-test --bench for timings. No candidate
 * tables are linked into G1. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../core/dsp.h"

static f32 full[SIN_N + 1];
static f32 reference(f32 t)
{
    f32 x = (t - (f32)ifloor(t)) * SIN_N;
    int i = (int)x;
    x -= (f32)i;
    i &= SIN_N - 1;
    return lerpf(full[i], full[i + 1], x);
}

static uint32_t bits(f32 f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

/* Every 16th knot is an anchor. Direct unsigned Q20 offsets are lossy.
 * The second model corrects a chord prediction in float representation
 * units. Use the same evaluation order when encoding and decoding. */
enum { K = 16, BLOCKS = SIN_QUARTER / K };
static f32 anchor[BLOCKS + 1];
static uint16_t delta[BLOCKS][K + 1];
static int16_t residual[BLOCKS][K + 1];

static f32 predict(int b, int k)
{
    return lerpf(anchor[b], anchor[b + 1], (f32)k / K);
}

static f32 knot(int b, int k, int chord)
{
    if (!chord)
        return anchor[b] + delta[b][k] * 0x1p-20f;
    uint32_t u = bits(predict(b, k)) + residual[b][k];
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static inline f32 compressed(f32 t, int chord)
{
    f32 x = (t - (f32)ifloor(t)) * SIN_N;
    int i = (int)x;
    x -= (f32)i;
    i &= SIN_N - 1;
    int rev = !!(i & SIN_QUARTER);
    int j = (i & (SIN_QUARTER - 1)) ^ (rev ? SIN_QUARTER - 1 : 0);
    int b = j / K, k = j % K;
    f32 y = lerpf(knot(b, k + rev, chord), knot(b, k + 1 - rev, chord), x);
    return i & (SIN_N / 2) ? 0.0f - y : y;
}
static f32 offsets(f32 t) { return compressed(t, 0); }
static f32 chords(f32 t) { return compressed(t, 1); }

static f32 phases[8192];
static volatile f32 sink;
static void bench(const char *name, size_t bytes, f32 (*fn)(f32))
{
    double best = 1e9;
    for (int rep = 0; rep < 5; rep++) {
        f32 sum = 0;
        clock_t start = clock();
        for (int r = 0; r < 512; r++)
            for (int i = 0; i < 8192; i++)
                sum += fn(phases[i]);
        double ns = (double)(clock() - start) * 1e9 / CLOCKS_PER_SEC / (512 * 8192);
        if (ns < best) best = ns;
        sink = sum;
    }
    printf("%s: %zu B, %.2f ns/call\n", name, bytes, best);
}

int main(int argc, char **argv)
{
    dsp_init();
    assert(sizeof sin_tab == 1026);
    for (int i = 0; i <= SIN_N; i++)
        full[i] = sin_turns((f32)i / SIN_N);
    assert(tsin(0) == 0 && tsin(0.25f) == 1 && tsin(0.5f) == 0 && tsin(0.75f) == -1);
    for (int i = 1; i <= SIN_QUARTER; i++)
        assert(sin_tab[i] >= sin_tab[i - 1]);
    f32 peak = 0;
    for (int i = -1048576; i <= 1048576; i++) {
        f32 t = (f32)i / 524288;
        f32 y = tsin(t);
        assert(y >= -1 && y <= 1);
        peak = maxf(peak, absf(y - reference(t)));
    }
    /* Half a quantization step plus FP32 interpolation rounding. */
    assert(peak <= 0.5f / 65535.0f + 2.0e-7f);
    assert(bits(tsin(-0x1p-30f)) == bits(reference(-0x1p-30f)));
    printf("sine: UINT16 quarter wave, max deviation across four turns %.9g\n", (double)peak);
    if (argc != 2 || strcmp(argv[1], "--bench")) return 0;
    for (int b = 0; b <= BLOCKS; b++) anchor[b] = full[b * K];
    f32 error = 0;
    for (int b = 0; b < BLOCKS; b++)
        for (int k = 0; k <= K; k++) {
            f32 y = full[b * K + k];
            int d = (int)((y - anchor[b]) * 0x1p20f + 0.5f);
            int e = (int)bits(y) - (int)bits(predict(b, k));
            assert(d >= 0 && d <= UINT16_MAX && e >= INT16_MIN && e <= INT16_MAX);
            delta[b][k] = (uint16_t)d;
            residual[b][k] = (int16_t)e;
            assert(bits(knot(b, k, 1)) == bits(y));
            error = maxf(error, absf(knot(b, k, 0) - y));
        }
    printf("max knot error: direct %.9g, chord exact\n", (double)error);
    for (int i = 0; i < 8192; i++) {
        phases[i] = i * (440.0f / 44100) + 0.7f * sin_turns(i * (661.0f / 44100));
        assert(bits(chords(phases[i])) == bits(reference(phases[i])));
    }
    bench("full", sizeof full, reference);
    bench("quarter", sizeof sin_tab, tsin);
    bench("direct", sizeof anchor + sizeof delta, offsets);
    bench("chord", sizeof anchor + sizeof residual, chords);
    return 0;
}
