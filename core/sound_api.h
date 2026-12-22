/* PI32v2 sound extension ABI 1. Synchronous Render-only calls. No pointers
 * survive the call. The module owns no globals and never runs in the ISR. */
#pragma once
typedef struct {
    void (*line)(float, float, float, float, float, float);
    void (*disc)(float, float, float, float);
    void (*ring)(float, float, float, float, float);
    void (*rect)(float, float, float, float, float);
    void (*glow)(float, float, float, float);
} SoundGraphics;
typedef struct {
    float time, level, knob[4];
} SoundFrame;
/* One dispatch function; 'word' selects an extension-specific entry. */
typedef void (*SoundExtension)(unsigned word, const SoundGraphics *, const SoundFrame *);
