/* Observe the audio consumer, not just the order of the input calls. */
#include <stdio.h>
#include "../../core/internal.h"

static void midi(uint8_t status, uint8_t note, uint8_t velocity)
{
    (void)velocity;
    printf(" %02x:%u", status, note);
}

int main(void)
{
    int32_t audio[256 * 2];
    h1_init(44100);
    opt[OPT_PEDAL] = 1;
    h1_midi_out(midi);
    h1_midi(0xb0, 64, 127);
    h1_key(0, 1);
    h1_key(4, 1);
    h1_key(4, 0);
    h1_key(0, 0);
    printf("held");
    h1_render(audio, 256);
    printf("\nreleased");
    h1_midi(0xb0, 64, 0);
    h1_render(audio, 256);
    printf("\n");

    h1_init(44100);
    h1_control_tick(100);
    h1_button(H1_BTN_EDIT, 1);
    printf("EDIT");
    for (unsigned ms = 350; ms <= 352; ++ms) {
        h1_control_tick(100 + ms);
        printf(" %u:%d", ms, h1_volume_ring());
    }
    printf("\n");
    return 0;
}
