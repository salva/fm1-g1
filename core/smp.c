/* h1 - playing the recordings: see smp.h. */
#include "smp.h"
#ifdef G1_LIBRARY
#include "sound_library.h"
#endif
#ifdef G1_XQ
#include "plunk_data.h"
extern const int32_t xq_transition[89][16];

/* At high pitches most output frames consume three or four source samples.
 * Decode those together, keeping the cubic's last four values in registers. */
static inline int xq_next(const uint8_t *codes, uint32_t j, int pred, int *step)
{
    unsigned code = codes[j >> 1] >> ((j & 1) * 4);
    int32_t transition = xq_transition[*step][code & 15];
    *step = transition & 255;
    return iclamp(pred + (transition >> 8), -32768, 32767);
}
#endif

int smp_pick(int bank, f32 pitch)
{
    const SmpBank *b = &smp_banks[bank >= 0 && bank < SMP_NBANK ? bank : 0];
    const SmpZone *z = &smp_zones[b->first];
    int i;
    for (i = 1; i < b->n; i++)                   /* (low to high: stop at the first that is further off than the last) */
        if (absf(z[i].key - pitch) >= absf(z[i - 1].key - pitch))
            break;
    return b->first + i - 1;
}

const SmpZone *smp_zone(int bank, uint32_t zone, f32 pitch)
{
    const SmpBank *b = &smp_banks[bank >= 0 && bank < SMP_NBANK ? bank : 0];
    if (zone < b->first || zone >= (uint32_t)b->first + b->n)
        zone = (uint32_t)smp_pick(bank, pitch);
    return &smp_zones[zone];
}

void smp_fit(const SmpZone *z, f32 pitch, f32 *g, f32 *t60)
{
    /* (a string an octave up goes round twice as often: half the loss a turn keeps its harmonics dying as fast
     * as they did, and a little faster) */
    f32 up = clampf(pitch - z->key - 6.0f, 0.0f, 48.0f);
    *g = 1.0f - (1.0f - z->g) * exp2fx(-up * (1.0f / 12.0f));
    *t60 = z->t60 * exp2fx(-up * (1.0f / 24.0f));
}

void smp_read(const SmpZone *z, SmpR *r, uint32_t inc, f32 gain, f32 *out, int n, int add)
{
#ifdef G1_LIBRARY
    if (!sound_samples) {
        if (!add) for (int j = 0; j < n; j++) out[j] = 0;
        return;
    }
    const uint8_t *d = sound_samples + z->off;
#else
    const uint8_t *d = smp_data + z->off;
#endif
    uint32_t len = z->len, loop = z->loop, frac = r->frac & 0xFFFFu, idx = r->idx;
    f32 a = r->w[0], b = r->w[1], c = r->w[2], e = r->w[3], pre = z->pre;
    int i;
#ifdef G1_XQ
    static const int8_t adjust[16] = {-1,-1,-1,-1,-1,-1,-1,-1,1,2,4,6,8,10,13,16};
    uint32_t bits = z->bits, zone = (uint32_t)(z - smp_zones);
    int pred = r->predictor, step = r->step;
    if (r->zone != zone || step > 88 || idx > len)
        idx = 0;
    r->zone = (uint8_t)zone;
    uint32_t base = idx >= loop ? loop : 0;
    const uint8_t *block = base ? d+z->restart : d;
    uint32_t limit = base ? len : loop;
    f32 scale = z->scale;
#endif
    if (inc > (8u << 16))                        /* (no zone is played that fast) */
        inc = 8u << 16;
    if (!(absf(a) < 64.0f && absf(b) < 64.0f && absf(c) < 64.0f && absf(e) < 64.0f))
        a = b = c = e = 0.0f;                    /* (not a reader's numbers) */
    for (i = 0; i < n; i++) {
        f32 t, x;
        frac += inc;
#ifdef G1_XQ
        if (frac >= 3u*65536 && bits == 4 && idx > base && idx+3 <= limit) {
            uint32_t j = idx-base-1;
            a = e;
            pred = xq_next(block+4, j, pred, &step);
            b = (f32)pred * scale;
            pred = xq_next(block+4, j+1, pred, &step);
            c = (f32)pred * scale;
            pred = xq_next(block+4, j+2, pred, &step);
            e = (f32)pred * scale;
            frac -= 3u*65536;
            idx += 3;
        }
#endif
        while (frac >= 65536u) {                 /* take up the next stored sample (eight at most) */
            frac -= 65536u;
            a = b;
            b = c;
            c = e;
            if (idx >= len)
                idx = loop;
            if (idx < len) {
#ifdef G1_XQ
                /* The sustain loop has its own predictor, including on the first pass. */
                if (idx == limit) {
                    base = loop;
                    limit = len;
                    block = d+z->restart;
                }
                uint32_t j = idx-base;
                if (!j) {
                    pred = (int16_t)(block[0] | (block[1] << 8));
                    step = block[2];
                } else if (bits == 4) {
                    pred = xq_next(block+4, j-1, pred, &step);
                } else {
                    uint32_t bit = (j-1)*5;
                    const uint8_t *p = block+4+(bit >> 3);
                    uint32_t s = plunk_steps[step];
                    uint32_t code = (p[0] | (p[1] << 8)) >> (bit & 7), mag = code & 15;
                    int delta = (int)((s >> 4) + ((mag & 8) ? s : 0) +
                                ((mag & 4) ? s>>1 : 0) + ((mag & 2) ? s>>2 : 0) + ((mag & 1) ? s>>3 : 0));
                    pred = iclamp(pred + ((code & 16) ? -delta : delta), -32768, 32767);
                    step = iclamp(step + adjust[mag], 0, 88);
                }
                e = (f32)pred * scale;
                idx++;
#else
                e = smp_mu[d[idx++]] + pre * e;
#endif
            } else {                             /* past a plucked zone's end */
                e *= pre;
                if (absf(e) < 1.0e-6f)
                    e = 0.0f;
            }
        }
        t = (f32)frac * (1.0f / 65536.0f);
        /* a cubic through the four stored samples around it */
        x = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - e + t * (3.0f * (b - c) + e - a)));
        if (add)
            out[i] += x * gain;
        else
            out[i] = x * gain;
    }
    r->frac = frac;
#ifdef G1_XQ
    r->predictor = (int16_t)pred;
    r->step = (uint8_t)step;
#endif
    r->idx = idx;
    r->w[0] = a;
    r->w[1] = b;
    r->w[2] = c;
    r->w[3] = e;
}
