/* Standalone host graph checks. Any storage access is a test failure. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app/bytes.h"
static const uint8_t *plat_data(unsigned off) { (void)off; abort(); }
#define plat_data_write(off, buf, n) (abort(), -1)
#define plat_data_erase(off) (abort(), -1)
#include "../app/g1fs.h"
#include "catalogue_graph.h"

static void reject(Catalogue *c, unsigned id, FsName name, unsigned parent, uint64_t ref)
{
    Catalogue before = *c;
    assert(cat_set(c, id, name, parent, ref) == FS_BAD);
    assert(!memcmp(c, &before, sizeof before));
}

static void hierarchy(void)
{
    Catalogue c = {0};
    FsName top = fs_name_pack("Top", 0), sub = fs_name_pack("Sub", 0);
    FsName file = fs_name_pack("song.g1", 1), renamed = fs_name_pack("Song.g1", 1);
    uint64_t backing = fs_name_pack("old.g1", 0) + 1;
    assert(cat_validate(&c) == FS_OK && !cat_find(&c, 0));
    assert(cat_set(&c, 169, top, 0, 0) == FS_OK);
    assert(cat_set(&c, 13, sub, 169, 0) == FS_OK);
    assert(cat_set(&c, 14, file, 13, backing) == FS_OK);
    assert(cat_find(&c, file & FS_NAME_MASK) == 14);
    assert(cat_parent(&c, 14) == 13 && cat_ref(&c, 14) == backing);
    reject(&c, 169, top, 13, 0);
    reject(&c, 13, sub, 13, 0);
    reject(&c, 13, sub, 14, 0);
    reject(&c, 13, sub, 1, 0);
    reject(&c, 13, sub, 0, top + 1);
    reject(&c, 13, 0, 0, 0);
    reject(&c, 1, file & FS_NAME_MASK, 0, top + 1);
    reject(&c, 1, renamed, 0, backing);
    assert(cat_set(&c, 14, renamed, 169, backing) == FS_OK);
    assert(!cat_find(&c, file) && cat_find(&c, renamed) == 14);
    assert(cat_parent(&c, 14) == 169 && cat_ref(&c, 14) == backing);
    assert(cat_set(&c, 13, 0, 0, 0) == FS_OK);
    assert(cat_set(&c, 14, 0, 0, 0) == FS_OK);
    assert(cat_set(&c, 169, 0, 0, 0) == FS_OK);
    assert(!memcmp(&c, &(Catalogue){0}, sizeof c));
}

static void encoding(void)
{
    Catalogue c = {0};
    FsName a = fs_name_pack("a", 0), mapped = a | FS_CONTIGUOUS;
    reject(&c, 0, a, 0, 0);
    reject(&c, 170, a, 0, 0);
    reject(&c, 1, a, 256, 0);
    reject(&c, 1, 0, 0, 2);
    reject(&c, 1, fs_name_pack("a.b", 0), 0, 0);
    reject(&c, 1, a | FS_RAM_EXEC, 0, 0);
    reject(&c, 1, a | FS_RESERVED, 0, 2);
    reject(&c, 1, a | (a << 12), 0, 2);
    reject(&c, 1, a, 0, 1);
    reject(&c, 1, a, 0, 65);
    reject(&c, 1, a, 0, FS_NAME_MASK + 3);
    reject(&c, 1, a, 0, FS_RESERVED + 1);
    reject(&c, 1, mapped, 0, 2);
    reject(&c, 1, mapped, 0, FS_RESERVED);
    reject(&c, 1, mapped, 0, FS_RESERVED + 65);
    assert(cat_set(&c, 14, mapped, 0, FS_RESERVED + 64) == FS_OK);
    const uint8_t row[17] = {[0] = 1, [7] = 0x40, [9] = 64, [16] = 0x80};
    assert(!memcmp(c.bytes + 221, row, sizeof row));
    reject(&c, 1, mapped + 1, 0, FS_RESERVED + 64);
    assert(cat_set(&c, 1, mapped + 1, 0, FS_RESERVED + 1) == FS_OK);
    assert(cat_set(&c, 2, a + 2, 0, FS_NAME_MASK + 1) == FS_OK);
    c.bytes[8] = 255;
    assert(cat_validate(&c) == FS_BAD);
    reject(&c, 14, 0, 0, 0);
    c.bytes[8] = 0;
    c.bytes[2872] = 1;
    assert(cat_validate(&c) == FS_BAD);
}

int main(void)
{
    /* Unused entry points of the unity-build headers. */
    (void)fs_mount; (void)fs_begin; (void)fs_step; (void)fs_gc; (void)fs_publish;
    (void)crc32_of;
    hierarchy();
    encoding();
    Catalogue chain = {0};
    for (unsigned id = 1; id <= 169; ++id) {
        char text[9];
        snprintf(text, sizeof text, "d%u", id);
        assert(cat_set(&chain, id, fs_name_pack(text, 0), id - 1, 0) == FS_OK);
    }
    reject(&chain, 1, cat_name(&chain, 1), 169, 0);
    puts("catalogue graph OK");
    return 0;
}
