#include "sound_api.h"

/* Two native words share one stateless module and resident drawing API. */
void sound_draw(unsigned word, const SoundGraphics *g, const SoundFrame *v)
{
    float r = 50 + 10*v->knob[word & 1] + 14*word;
    g->ring(120, 120, r, 2, 0.3f + 0.6f*v->level);
}
