/* A serializer must never normalize the live recording or advance another
 * owner's durability token. An odd destination is legal on the FM-1. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../core/internal.h"

int main(void)
{
    uint8_t input[] = {'H','1','L','P', 2,0, 2,0, 96,0,0,0,
                       0,0,60,1,1,1,100,0, 24,0,60,0,1,1,0,0};
    uint8_t save[H1_LOOP_MAX + 1], wire[H1_LOOP_MAX], meta[H1_META_N];
    uint32_t n, m;
    h1_init(44100);
    assert(!h1_loop_load(input, sizeof input));
    assert(st.layer[0].part == 1);
    st.layer[0].part = 0; /* layer detached, but still referenced by live events */
    assert(!h1_loop_copy(save + 1, &n) && n == sizeof input);
    assert(!save[1 + 17] && !save[1 + 25]);
    st.layer[0].part = 1;
    assert(!h1_export_copy(wire, &m, meta));
    assert(m == n && !memcmp(input, wire, n) && meta[6] == 1);
    assert(!save[1 + 17]);
    h1_loop_saved(); /* acknowledges the detached image, never the export */
    assert(h1_loop_dirty());
    assert(!h1_loop_copy(save + 1, &n));
    h1_loop_saved();
    assert(!h1_loop_dirty() && !memcmp(wire, save + 1, n));
    puts("Snapshot: detached layer, unaligned output and independent acknowledgement OK");
}
