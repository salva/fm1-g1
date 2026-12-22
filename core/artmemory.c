#include "internal.h"

#ifdef G1_ART_FILES
ArtStorage art_storage H1_POOL;

/* Access the enclosing object's byte representation. The typed state is
 * always at offset zero, as required by the generated native bindings. */
uint8_t *art_reserve_file(unsigned owner, unsigned size)
{
#define PAIR_SIZE(name, bytes) {sizeof(g_art.name), bytes},
    static const struct { uint16_t state, code; } layout[] = { G1_ART_FILES(PAIR_SIZE) };
#undef PAIR_SIZE
    _Static_assert(ART_COUNT(layout) == NINST, "missing animation layout");
    if (owner >= NINST || !size || layout[owner].code != size) return NULL;
    unsigned n = layout[owner].state;
    uint8_t *base = (uint8_t *)&art_storage;
    for (unsigned i = 0; i < n; i++) base[i] = 0;
    return base + n;
}
#endif
