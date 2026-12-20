/* Host-only: observe every write before storage conversion, single-core only. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static float low[5], high[5];
static unsigned long count[5], clips[5];

static void report(void)
{
    for (int i = 0; i < 5; i++)
        fprintf(stderr, "LINE %d %.9g %.9g %lu %lu\n", i, low[i], high[i], count[i], clips[i]);
}

void delay_probe(int lane, float value, float scale)
{
    static int started;
    if (!started) {
        atexit(report);
        started = 1;
    }
    if (!isfinite(value)) abort();
    if (value < low[lane]) low[lane] = value;
    if (value > high[lane]) high[lane] = value;
    count[lane]++;
    if (fabsf(value) * scale > 32767.0f) clips[lane]++;
}
