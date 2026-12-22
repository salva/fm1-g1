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

/* Trusted assembled firmware only. Foreground, non-reentrant. */
#ifdef G1_ART_FILES
#define G1_TYPED_FRAMES 1
#endif
#ifdef G1_TYPED_FRAMES
#include "forth/limits.inc"
/* Only one Render continuation can be live. These typed layouts are
 * resolved at build time. Stock, overlay and transport reuse the same
 * scratch without allocator calls, including when a frame is suspended. */
#define ART_FRAME(name, n, a, d, r) \
    struct { ArtCell local[n], data[d]; f32 scratch[a]; const uint8_t *ret[r]; } name;
typedef union {
    ART_LAYOUTS(ART_FRAME)
    ArtCell custom[17];
} ArtFrames;
#undef ART_FRAME
extern ArtFrames art_frames;
void art_execute(const uint8_t *, const Vis *, void *const *, ArtNative,
                 ArtCell *, ArtCell *, const uint8_t **, f32 *);
#define ART_INVOKE(name, code, vis, globals, native) \
    art_execute(code, vis, globals, native, art_frames.name.local, art_frames.name.data, \
                art_frames.name.ret, art_frames.name.scratch)
#else
#define ART_INVOKE(name, code, vis, globals, native) art_run(code, vis, globals, native)
void art_run(const uint8_t *code, const Vis *vis, void *const *globals, ArtNative native);
#endif

/* Control owns these three arrays on its stack. No graphics, scratch
 * arrays or polling in Control programs, even when Render is suspended. */
void panel_run(const uint8_t *code, void *const *globals, ArtNative native,
               ArtCell *local, ArtCell *data, const uint8_t **ret);

#ifdef G1_APP_HOST
/* Verified ( -- ) entries only. Caller reserves turn fuel and supplies
 * compiler-sized stacks. Return 0 on fault, exhaustion or dirty STOP. */
int control_run(const uint8_t *code, ArtNative native, ArtCell *data,
                const uint8_t **ret, unsigned *fuel, const unsigned *fault);
#endif
