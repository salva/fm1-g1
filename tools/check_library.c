/* Read-only Companion preflight using exactly the device GFP1 mount, root
 * selection, decompression and CRC rules. stdin: complete 1 MiB snapshot.
 * stdout: live files as key, byte count (little endian u32), payload. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define G1_LIBRARY 1
#include "../app/bytes.h"
static uint8_t flash[1048576];
static const uint8_t *plat_data(unsigned off) { return off < sizeof flash ? flash+off : NULL; }
static int plat_data_write(unsigned off, const void *buf, unsigned n) { return -1; }
static int plat_data_erase(unsigned off) { return -1; }
#include "../app/g1fs.h"

static int emit(unsigned at, const uint8_t *p, unsigned n)
{
    return fwrite(p, 1, n, stdout) != n;
}

int main(void)
{
    if (fread(flash, 1, sizeof flash, stdin) != sizeof flash || getchar() != EOF ||
        fs_mount() || fs.reclaim || fs_mark(-1) || !fs.root[FS_WORK] ||
        fs_at(fs.root[FS_WORK])[4] != FS_ROOT) {
        fprintf(stderr, "Cannot verify GFP1: missing work, damaged volume or pending recovery\n");
        return 1;
    }
    fprintf(stderr, "GFP1: %u sectors, %u free pages before save/GC reserves\n", fs_capacity(), fs_free());
    for (unsigned k = 0; k < FS_KEYS; k++) {
        if (!fs.root[k] || fs_at(fs.root[k])[4] == FS_DELETE) continue;
        uint8_t header[8];
        wr32(header, k);
        wr32(header+4, rd32(fs_at(fs.root[k])+24));
        if (emit(0, header, 8) || fs_read(k, emit, 0, -1)) return 1;
    }
    return fflush(stdout) != 0;
}
