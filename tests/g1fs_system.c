/* Included by g1fs_system.py with the actual linked target's SYS2 configuration. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../app/bytes.h"
#define FS_SECTOR 0x53463147u
#include "../app/g1fs_system.h"

static unsigned polls;
static void nested_control(void)
{
    ++polls;
    assert(g1_forth_file(SYS_BUTTONS));
}
void (*g_poll_fn)(void) = nested_control;

int main(int argc, char **argv)
{
    uint8_t raw[SYS_ART_SIZE + 1], decoded[SYS_ART_SIZE], damaged[SYS_SIZE];
    assert(argc == 20 && sizeof _g1_system == SYS_SIZE);
    assert(!g1_forth_file(0) && !g1_forth_file(argc));
#ifdef G1_ART_FILES
    assert(g1_forth_prepare(SYS_BUTTONS) && g1_forth_prepare(SYS_TRANSPORT));
    assert(g1_forth_prepare(SYS_POLICY));
#endif
    for (unsigned key = 1; key < (unsigned)argc; ++key) {
        FILE *file = fopen(argv[key], "rb");
        assert(file);
        unsigned size = fread(raw, 1, sizeof raw, file);
        assert(feof(file) && size && size <= sizeof decoded);
        fclose(file);
#ifdef G1_ART_FILES
        if (key > SYS_FILES) {
            unsigned before = polls;
            assert(!g1_forth_file(key) && polls == before);
            assert(g1_forth_prepare(key));
        }
#endif
        const uint8_t *program = g1_forth_file(key);
        assert(program && !memcmp(program, raw, size));
        /* Suspended return addresses stay valid across a Control pass. */
        assert(g1_forth_file(SYS_BUTTONS) && g1_forth_file(SYS_TRANSPORT));
        assert(g1_forth_file(key) == program && !memcmp(program, raw, size));
        if (key > SYS_FILES) {
#ifdef G1_ART_FILES
            unsigned before = polls;
            for (int i = 0; i < 100; i++) assert(g1_forth_file(key) == program);
            g1_art_reset();
            assert(!g1_forth_file(key) && before == polls);
#endif
            continue;
        }
        assert(sys_read(_g1_system, key, decoded, size - 1, NULL));
        memcpy(damaged, _g1_system, SYS_SIZE);
        unsigned entry = 16 + (key - 1) * 12;
        unsigned start = rd32(damaged + entry) >> 16;
        unsigned bytes = rd32(damaged + entry + 4) & 65535u;
        damaged[entry + 8] ^= 1; /* directory from a mismatched release */
        assert(sys_read(damaged, key, decoded, sizeof decoded, NULL));
        damaged[entry + 8] ^= 1;
        damaged[SYS_TABLE] ^= 1; /* shared prefix counts */
        assert(sys_read(damaged, key, decoded, sizeof decoded, NULL));
        damaged[SYS_TABLE] ^= 1;
        damaged[start + 1] ^= 1;
        assert(sys_read(damaged, key, decoded, sizeof decoded, NULL));
        assert(sys_unpack(_g1_system + SYS_TABLE, _g1_system + start, bytes - 1, decoded, size, NULL));
    }
    assert(polls);
    /* Single-bit codes: 0 = 'x', 1 = match length three. Distance one
     * uses four zero bits. All unused bits must be zero. */
    const uint8_t table[608] = {2, [32] = 'x', [34] = 1, [35] = 1};
    const uint8_t bad[] = {0x80}, repeat[] = {0x40}, padding[] = {0x41};
    assert(sys_unpack(table, bad, 1, decoded, 3, NULL)); /* no history */
    assert(sys_unpack(table, repeat, 1, decoded, 3, NULL)); /* output overflow */
    assert(sys_unpack(table, padding, 1, decoded, 4, NULL));
    assert(!sys_unpack(table, repeat, 1, decoded, 4, NULL) && !memcmp(decoded, "xxxx", 4));
    puts("G1FS SYS2: device files, corruption rejection and cache ownership passed");
}
