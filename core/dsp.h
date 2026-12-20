/* h1 - DSP bricks the instruments share. Header-only, single precision. */
#pragma once
#include "mathx.h"

#define SIN_N 2048
#define SIN_QUARTER (SIN_N / 4)
#ifndef G1_SINE_FP16
#define G1_SINE_FP16 0
#endif
#if G1_SINE_FP16
#ifdef __PI32V2__
typedef __fp16 SineSample;   /* JieLi R3 ftof; storage only */
#else
typedef _Float16 SineSample;
#endif
#else
typedef f32 SineSample;
#endif
extern SineSample sin_tab[SIN_QUARTER + 1];
void dsp_init(void);

/* sin(2*pi*t) from the table, t in turns. Share the fold across instruments. */
f32 tsin(f32 t);

/* MIDI note to Hz (fractional notes fine) */
static inline f32 mtof(f32 n) { return 440.0f * exp2fx((n - 69.0f) * (1.0f / 12.0f)); }

/* the polynomial band-limited step: subtract at a saw's wrap, add/subtract at a pulse's edges */
static inline f32 blep(f32 t, f32 dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}
static inline f32 saw_bl(f32 ph, f32 dt) { return 2.0f * ph - 1.0f - blep(ph, dt); }
static inline f32 pulse_bl(f32 ph, f32 dt, f32 duty)
{
    f32 p2 = ph + 1.0f - duty;
    if (p2 >= 1.0f) p2 -= 1.0f;
    return (ph < duty ? 1.0f : -1.0f) + blep(ph, dt) - blep(p2, dt) - (2.0f * duty - 1.0f);
}

/* a state-variable filter (trapezoidal): stable at any cutoff, clean under modulation */
typedef struct Svf { f32 g, k, a1, a2, a3; } Svf;
static inline void svf_set(Svf *f, f32 fc, f32 q, f32 isr)
{
    f32 x = fc * isr;
    if (x > 0.42f) x = 0.42f;
    if (x < 0.0002f) x = 0.0002f;
    f->g = tanfx(H1_PI * x);
    f->k = 1.0f / q;
    f->a1 = 1.0f / (1.0f + f->g * (f->g + f->k));
    f->a2 = f->g * f->a1;
    f->a3 = f->g * f->a2;
}
/* one sample; s = two state floats. lp is returned, *bp and *hp optional by the macro below */
#define SVF_TICK(f, s, x, lp, bp) do { \
        f32 v3_ = (x) - (s)[1]; \
        f32 v1_ = (f).a1 * (s)[0] + (f).a2 * v3_; \
        f32 v2_ = (s)[1] + (f).a2 * (s)[0] + (f).a3 * v3_; \
        (s)[0] = 2.0f * v1_ - (s)[0]; \
        (s)[1] = 2.0f * v2_ - (s)[1]; \
        (lp) = v2_; (bp) = v1_; \
    } while (0)

/* white noise from a 32-bit state */
static inline f32 noise_s(uint32_t *s) { return (f32)(int32_t)rng_next(s) * (1.0f / 2147483648.0f); }

/* a one-pole coefficient for a time constant in seconds, used once per control block */
static inline f32 onepole_k(f32 seconds, f32 rate)
{
    if (seconds <= 0.0f) return 1.0f;
    return 1.0f - exp2fx(-1.442695f / (seconds * rate));
}
