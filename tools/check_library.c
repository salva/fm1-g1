/* Read-only Companion preflight using exactly the device journal mount, root
 * selection, decompression and CRC rules. stdin: complete 1 MiB snapshot.
 * stdout: packed entry (LE64), byte count (LE32), payload. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define G1_LIBRARY 1
#include "../app/bytes.h"
static uint8_t flash[1048576];
static const uint8_t *plat_data(unsigned off) { return off < sizeof flash ? flash+off : NULL; }
static int plat_data_write(unsigned off, const void *buf, unsigned n) { return -1; }
static int plat_data_erase(unsigned off) { return -1; }
#include "../app/g1fs.h"
#if G1_CATALOGUE
#define PROFILE "GFP2"
#else
#define PROFILE "GFP1"
#endif

static int emit(unsigned at, const uint8_t *p, unsigned n)
{
    return fwrite(p, 1, n, stdout) != n;
}

int main(int argc, char **argv)
{
#ifdef G1_DYNAMIC
    if (argc != 3) return 1;
    g1_first = strtoul(argv[2], NULL, 0);
#else
    if (argc != 2) return 1;
#endif
    if (fread(flash, 1, sizeof flash, stdin) != sizeof flash || getchar() != EOF ||
        fs_mount() || fs.reclaim || fs_mark(-1) || !fs.root[FS_WORK] ||
        fs_at(fs.root[FS_WORK])[4] != FS_ROOT
#if G1_CATALOGUE
        || !fs.root[FS_CAT_KEY]
#endif
        ) {
        fprintf(stderr, "Cannot verify " PROFILE ": missing required root, damaged volume or pending recovery\n");
        return 1;
    }
    fprintf(stderr, PROFILE ": %u sectors, %u free pages before save/GC reserves\n", fs_capacity(), fs_free());
    if (!strcmp(argv[1], "pages")) {
        /* Physical pointers are not part of journal descriptors. Copy each
         * marked immutable page once, even when 32 projects share it.
         * Tombstones and completed reclaim intents have no new referent. */
        for (unsigned s = 0; s < FS_N; s++) {
            if (!fs.ready[s]) continue;
            if (emit(0, fs_at(16*s), 256)) return 1;
            for (unsigned i = 1; i <= 14; i++) if (fs.live[s] & (1u << i)) {
                const uint8_t *p = fs_at(16*s+i);
                if (p[4] != FS_DELETE && emit(0, p, 256)) return 1;
            }
        }
        return fflush(stdout) != 0;
    }
    for (unsigned k = 0; k < FS_KEYS; k++) {
        if (!fs.root[k] || fs_at(fs.root[k])[4] == FS_DELETE) continue;
        uint8_t header[12];
        fs_putid(header, fs.names[k]);
        wr32(header+8, rd32(fs_at(fs.root[k])+24));
        if (emit(0, header, 12) || fs_read_name(fs.names[k], emit)) return 1;
    }
    return fflush(stdout) != 0;
}
