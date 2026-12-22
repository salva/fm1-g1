#pragma once
#include <stdint.h>

/* A token may straddle any number of output requests. The source always
 * starts at byte zero. Journal reads can use their own output as history. */
typedef struct {
    unsigned in, at, flags, bits, distance, left;
} FsLzCursor;
typedef struct {
    FsLzCursor cursor;
    uint8_t ring[2048];
} FsLz;

static int fs_lz_decode(FsLzCursor *s, uint8_t *ring, const uint8_t *src,
                        unsigned bytes, unsigned size, uint8_t *out, unsigned capacity)
{
    unsigned n = 0;
    while (s->at < size && n < capacity) {
        if (!s->left) {
            if (!s->bits) {
                if (s->in == bytes) return -1;
                s->flags = src[s->in++];
                s->bits = 8;
            }
            if (s->flags & 1) {
                if (bytes - s->in < 2) return -1;
                unsigned t = src[s->in] | (unsigned)src[s->in + 1] << 8;
                s->in += 2;
                s->left = 3 + (t >> 12);
                s->distance = 1 + (t & 4095);
                if (s->distance > 2048 || s->distance > s->at || s->left > size - s->at)
                    return -1;
            } else if (s->in == bytes) return -1;
            s->flags >>= 1;
            s->bits--;
        }
        uint8_t c;
        if (s->left) {
            unsigned from = s->at - s->distance;
            c = ring ? ring[from & 2047] : out[from];
            s->left--;
        } else c = src[s->in++];
        if (ring) ring[s->at & 2047] = c;
        out[n++] = c;
        s->at++;
    }
    if (s->at == size && (s->in != bytes || s->flags)) return -1;
    return (int)n;
}

static inline int fs_lz_next(FsLz *state, const uint8_t *src, unsigned bytes,
                             unsigned size, uint8_t *out, unsigned capacity)
{
    return fs_lz_decode(&state->cursor, state->ring, src, bytes, size, out, capacity);
}

static int fs_unpack(const uint8_t *x, unsigned n, uint8_t *out, unsigned want)
{
    FsLzCursor cursor = {0};
    return fs_lz_decode(&cursor, 0, x, n, want, out, want) < 0 ? -1 : 0;
}

/* Storage only: one candidate per hash, at most 18 comparisons per token.
 * Even all literals fit in eight DATA pages: 1640 + 205 <= 8 * 232. */
static unsigned fs_pack(const uint8_t *x, unsigned n, uint8_t *out)
{
    static uint16_t last[256];
    unsigned i = 0, at = 0;
    if (n > 1640) return 0;
    for (unsigned j = 0; j < 256; j++) last[j] = 0;
    while (i < n) {
        unsigned flags = at++;
        out[flags] = 0;
        for (unsigned bit = 1; bit < 256 && i < n; bit <<= 1) {
            unsigned len = 0, prev = 0;
            if (n - i >= 3) {
                unsigned h = (x[i] * 31u + x[i+1] * 7u + x[i+2]) & 255;
                prev = last[h];
                last[h] = (uint16_t)(i + 1);
                if (prev) {
                    --prev;
                    while (len < 18 && i + len < n && x[prev + len] == x[i + len]) len++;
                }
            }
            if (len < 3) out[at++] = x[i++];
            else {
                unsigned t = ((len - 3) << 12) | (i - prev - 1);
                out[flags] |= (uint8_t)bit;
                out[at++] = (uint8_t)t;
                out[at++] = (uint8_t)(t >> 8);
                i += len;
            }
        }
    }
    return at;
}
