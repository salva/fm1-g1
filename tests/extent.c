/* Binary GFX1 oracle: stdin image -> repeated little-endian name, size, data. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app/bytes.h"

static uint8_t blank[4096];
static const uint8_t *plat_data(unsigned off) { return blank + off % 4096; }
static int plat_data_write(unsigned off, const void *buf, unsigned n) { abort(); }
static int plat_data_erase(unsigned off) { abort(); }
#define G1_EXTENTS 1
#include "../app/g1fs.h"
#include "../app/fs_extent.h"

static int dump(const FsExtents *v)
{
    FsExtent f;
    for (unsigned i = 0; i < FS_DRAWERS; i++)
        if (fs_slot(fs_drawer_name(i) | FS_COMPRESSED) != FS_KEYS ||
            fs_parent(128+i) != (i < 4 ? 0u : 4u)) return 1;
    if (fs_parent(0) != 1 || fs_parent(32) != 1 || fs_parent(33) != 2 ||
        fs_parent(34) != 2 || fs_parent(35) != 1) return 1;
    if (!fs_extent_lookup(v, fs_default_name(0), &f)) return 1;
    for (uint32_t i = 0; i < v->count; ++i) {
        const uint8_t *e = fs_extent_entry(v, i);
        FsName word = fs_id(e);
        const uint8_t *p = v->base + rd32(e + 8);
        if (fs_slot(word & FS_NAME_MASK) != FS_KEYS ||
            fs_extent_lookup(v, word ^ ~FS_NAME_MASK, &f) || f.name != word ||
            f.stored != p || f.bytes != rd32(e + 12) || f.size != rd32(e + 16) ||
            f.logical != ((word & FS_COMPRESSED) ? NULL : p)) return 1;
        uint8_t *data = malloc(f.size);
        if (!data) return 1;
        uint8_t header[12];
        fs_putid(header, f.name);
        wr32(header + 8, f.size);
        int failed = !fs_extent_copy(&f, data, f.size - 1) ||
                     fs_extent_copy(&f, data, f.size) ||
                     fwrite(header, 1, sizeof header, stdout) != sizeof header ||
                     fwrite(data, 1, f.size, stdout) != f.size;
        free(data);
        if (failed) return 1;
    }
    return fflush(stdout) != 0;
}

int main(void)
{
    uint8_t header[20];
    if (fread(header, 1, sizeof header, stdin) != sizeof header) return 1;
    uint32_t n = rd32(header + 12);
    if (n < sizeof header || n > 1048576 || (n & 3)) return 1;
    uint8_t *image = malloc(n);
    if (!image) return 1;
    memcpy(image, header, sizeof header);
    memset(blank, 255, sizeof blank);
    FsExtents v = {0};
    int failed = fread(image + 20, 1, n - 20, stdin) != n - 20 ||
                 getchar() != EOF || ferror(stdin) || fs_mount() != FS_OK ||
                 fs_extent_mount(&v, image, n) || dump(&v);
    free(image);
    return failed;
}
