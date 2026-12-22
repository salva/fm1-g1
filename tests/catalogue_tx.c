/* Standalone host test; the only storage is the array below. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define G1_DYNAMIC 1
#include "../app/bytes.h"

static uint8_t flash[1048576];
static unsigned programs, fail_at;
static const uint8_t *plat_data(unsigned off)
{
    assert((off >= 0x93000 && off < 0xe0000) || (off >= 0xe5000 && off < 0xff000));
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    assert(n == 256 && !(off % n) && off % 4096 != 3840 && ring_blank(plat_data(off), n));
    if (++programs == fail_at) return -1;
    memcpy(flash + off, buf, n);
    return 0;
}
static int plat_data_erase(unsigned off)
{
    (void)off;
    assert(0 && "unexpected erase");
    return -1;
}
#include "../app/g1fs.h"
#include "catalogue_tx.h"

static FsName key;
static uint8_t image[2873], got[2873];
static void reset(void)
{
    memset(flash, 255, sizeof flash);
    memset(image, 0, sizeof image);
    programs = fail_at = 0;
    assert(fs_mount() == FS_OK);
}
static int collect(unsigned at, const uint8_t *p, unsigned n)
{
    assert(n == 221 && at % n == 0 && at + n <= sizeof got);
    memcpy(got + at, p, n);
    return 0;
}
static uint64_t check(void)
{
    uint64_t rev;
    assert(!fs_mount() && !fs_read_name(key, collect) && !memcmp(got, image, sizeof got));
    memset(got, 0xff, sizeof got);
    assert(!cat_load(key, got, &rev) && !memcmp(got, image, sizeof got));
    assert(rev && rev == fs_id(fs_at(fs.root[fs_lookup(key)]) + 8));
    return rev;
}
static void sharing(void)
{
    reset();
    uint64_t rev = 99;
    assert(cat_load(key, got, &rev) == FS_BAD && rev == 99);
    assert(cat_commit(key, image, rev) == FS_BAD);
    assert(cat_commit(key | FS_COMPRESSED, image, 0) == FS_BAD && !programs);
    assert(!cat_commit(key, image, 0) && programs == 15); /* header, 13 DATA, ROOT */
    rev = check();
    const uint8_t *first = fs_at(fs.root[fs_lookup(key)]);
    assert(!cat_commit(key, image, rev) && cat_commit(key, image, 0) == FS_BAD);
    assert(programs == 15 && check() == rev);
    image[220] = 1; image[221] = 2; image[2872] = 3;
    assert(!cat_commit(key, image, rev) && programs == 20);
    uint64_t next = check();
    assert(next > rev && cat_commit(key, image, rev) == FS_BAD && programs == 20);
    const uint8_t *last = fs_at(fs.root[fs_lookup(key)]);
    for (unsigned i = 0; i < 13; ++i) {
        unsigned off = 88 + 11 * i;
        assert((fs_id(first + off) != fs_id(last + off)) == (i < 2 || i == 12));
    }
    image[0] = 4;
    fail_at = programs + 2; /* DATA succeeds, ROOT fails */
    assert(cat_commit(key, image, next) == FS_IO && fs.blocked);
    image[0] = 0;
    assert(check() == next);
    assert(!fs_publish_name(key, -1) && !fs_mount());
    unsigned before = programs;
    assert(cat_load(key, got, &rev) == FS_BAD && cat_commit(key, image, 0) == FS_BAD);
    assert(cat_commit(key, image, next) == FS_BAD && programs == before);
}
static void geometry(void)
{
    reset();
    FsSpan src[4] = {{image, sizeof image}};
    assert(!fs_begin_name(key, src));
    assert(cat_commit(key, image, 0) == FS_BAD && !programs);
    while (fs.tx.busy) assert(fs_step() <= FS_BUSY);
    uint64_t rev = fs_id(fs_at(fs.root[fs_lookup(key)]) + 8);
    unsigned before = programs;
    assert(cat_load(key, got, &rev) == FS_BAD && cat_commit(key, image, rev) == FS_BAD);
    assert(programs == before);

    reset();
    assert(!cat_commit(key, image, 0));
    rev = check();
    /* Equal payloads: aliasing two descriptors still passes generic file CRC. */
    uint8_t *r = flash + fs_address(fs.root[fs_lookup(key)]);
    memcpy(r + 99, r + 88, 11);
    wr32(r + 20, fs_crc(r));
    assert(!fs_mount());
    before = programs;
    assert(cat_load(key, got, &rev) == FS_BAD && cat_commit(key, image, rev) == FS_BAD);
    assert(programs == before);
}
static void admission(void)
{
    reset();
    assert(!cat_commit(key, image, 0));
    uint64_t rev = check();
    /* Unpublished pages consume space without affecting live density. */
    while (fs_free() > FS_KEEP + FS_WORK_PAGES + 2) {
        assert(!fs_prepare_page(-1));
        fs_record(fs.page, FS_DATA, 65535, ++fs.high, 0, 1);
        assert(fs_append(fs.page, -1));
    }
    unsigned before = programs;
    image[0] = image[221] = 1;
    assert(cat_commit(key, image, rev) == FS_SPACE && programs == before);
    image[221] = 0;
    assert(!cat_commit(key, image, rev) && fs_free() == FS_KEEP + FS_WORK_PAGES);
    rev = check();
    before = programs;
    assert(!cat_commit(key, image, rev) && programs == before);

    reset();
    /* 7 * 120 + 60 = 900 live pages on 103 sectors. */
    static uint8_t full[FS_MAX];
    FsSpan src[4] = {{full, sizeof full}};
    for (unsigned i = 1; i <= 8; ++i) {
        if (i == 8) src[0].n = 7 * FS_CHUNK + 2 * FS_PAY + 1;
        assert(!fs_begin_name(fs_default_name(i), src));
        while (fs.tx.busy) assert(fs_step() <= FS_BUSY);
    }
    before = programs;
    assert(fs_free() > FS_KEEP + FS_WORK_PAGES + 14);
    assert(cat_commit(key, image, 0) == FS_SPACE && programs == before);
}
int main(void)
{
    g1_first = G1_MAX_SECTOR;
    key = fs_name_pack("tree.bi", 0);
    sharing();
    geometry();
    admission();
    puts("catalogue transactions: OK");
}
