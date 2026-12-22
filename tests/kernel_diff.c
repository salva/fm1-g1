/* Host core oracle. Write the actual PCM, stems, panel and state, not counters. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/h1.h"

static int16_t channels[256][8];
static int16_t *stems(uint32_t off, uint32_t *n)
{
    assert(off < 256);
    *n = 256-off;
    return channels[off];
}
static void emit(const void *p, size_t n)
{
    assert(fwrite(p,1,n,stdout) == n);
}
int main(void)
{
    unsigned starts = 0;
    for (int i = 0; i < 16; ++i) {
        for (int a = 0; a < 9 && *h1_algo_name(i,a); ++a) {
            h1_init(44100);
            h1_stems(stems,8);
            h1_control_set(H1_ENC_PRESET,i);
            h1_control_set(H1_ENC_ALGO,a);
            assert(h1_instrument() == i && h1_algorithm() == a);
            for (unsigned j = 0; j < 72; ++j) {
                if (j < 8) h1_midi(0x90,48+3*j,100);
                if (j == 16) h1_encoder(H1_ENC_K1,3);
                if (j == 22 || j == 26) h1_button(H1_BTN_EDIT,j == 22);
                if (j == 24) h1_encoder(H1_ENC_SELECT,-3);
                if (j >= 44 && j < 52) h1_midi(0x80,48+3*(j-44),0);
                int32_t lr[512];
                memset(channels,0,sizeof channels);
                h1_render(lr,256);
                emit(lr,sizeof lr);
                emit(channels,sizeof channels);
                if (!(j%3)) {
                    h1_frame(17*(1+j/3));
                    uint32_t leds[] = {h1_key_leds(),h1_button_leds()};
                    emit(leds,sizeof leds);
                    emit(h1_framebuffer(),H1_FB_BYTES);
                }
            }
            uint32_t n;
            const void *state = h1_state(&n);
            emit(&n,sizeof n);
            emit(state,n);
            ++starts;
        }
    }
    assert(starts == 129);
}
