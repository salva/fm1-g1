/* Included by g1fs_system.py with the actual linked target's SYS1 configuration. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../app/bytes.h"
#define FS_SECTOR 0x53463147u
#include "../app/g1fs_system.h"

int main(int argc, char **argv)
{
    uint8_t raw[SYS_ART_SIZE + 1], decoded[SYS_ART_SIZE], damaged[SYS_SIZE];
    assert(argc == SYS_FILES + 1 && sizeof _g1_system == SYS_SIZE);
    assert(!g1_forth_file(0) && !g1_forth_file(SYS_FILES + 1));
    for (unsigned key = 1; key <= SYS_FILES; ++key) {
        FILE *file = fopen(argv[key], "rb");
        assert(file);
        unsigned size = fread(raw, 1, sizeof raw, file);
        assert(feof(file) && size && size <= sizeof decoded);
        fclose(file);
        const uint8_t *program = g1_forth_file(key);
        assert(program && !memcmp(program, raw, size));
        /* Suspended return addresses stay valid across a Control pass. */
        assert(g1_forth_file(SYS_BUTTONS) && g1_forth_file(SYS_TRANSPORT));
        assert(g1_forth_file(key) == program && !memcmp(program, raw, size));
        assert(sys_read(_g1_system, key, decoded, size - 1));
        memcpy(damaged, _g1_system, SYS_SIZE);
        unsigned entry = 16 + (key - 1) * 12;
        unsigned start = rd32(damaged + entry) >> 16;
        unsigned bytes = rd32(damaged + entry + 4) & 65535u;
        damaged[entry + 8] ^= 1; /* directory from a mismatched release */
        assert(sys_read(damaged, key, decoded, sizeof decoded));
        damaged[entry + 8] ^= 1;
        damaged[start + 1] ^= 1; /* first literal */
        assert(sys_read(damaged, key, decoded, sizeof decoded));
        assert(sys_unpack(_g1_system + start, bytes - 1, decoded, size));
    }
    const uint8_t bad[] = {1, 0, 0};
    assert(sys_unpack(bad, sizeof bad, decoded, 3)); /* no history */
    const uint8_t repeat[] = {2, 'x', 0, 0};
    assert(sys_unpack(repeat, sizeof repeat, decoded, 3)); /* output overflow */
    assert(!sys_unpack(repeat, sizeof repeat, decoded, 4) && !memcmp(decoded, "xxxx", 4));
    puts("G1FS SYS1: device files, corruption rejection and cache ownership passed");
}
