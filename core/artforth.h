#pragma once
#include "internal.h"

typedef union ArtCell {
    int32_t i;
    uint32_t u;
    f32 f;
    void *p;
} ArtCell;

/* s points at argument zero, also the result slot for a returning native. */
typedef void (*ArtNative)(unsigned id, ArtCell *s);

#ifdef G1_SYSTEM
const uint8_t *g1_forth_file(unsigned key);
#endif

/* Trusted assembled firmware only. Foreground, non-reentrant. Compile with
 * -ffp-contract=off. Locals and scratch are not cleared between runs. */
void art_run(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native);

/* Control owns these three arrays on its stack. No graphics, scratch
 * arrays or polling in Control programs, even when Render is suspended. */
void panel_run(const uint8_t *code, void *const *globals, ArtNative native,
               ArtCell *local, ArtCell *data, const uint8_t **ret);
