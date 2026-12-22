/* cc -O2 tests/gfp2.c -o build/gfp2. With --flash, emit a physical
 * preflight fixture (opaque catalogue payload, no namespace semantics). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define G1_CATALOGUE 1
#define G1_DYNAMIC 1
#include "../app/bytes.h"

static uint8_t flash[1048576], snapshot[1048576];
static unsigned ops, cut, prefix;
static const uint8_t *plat_data(unsigned off)
{
    assert((off >= 0x71000 && off < 0xe0000) || (off >= 0xe5000 && off < 0xff000));
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    assert(n == 256 && !(off % 256) && off % 4096 != 3840 && ring_blank(plat_data(off), n));
    memcpy(flash + off, buf, ++ops == cut ? prefix : n);
    return ops == cut;
}
static int plat_data_erase(unsigned off)
{
    assert(!(off % 4096) && plat_data(off));
    memset(flash + off, 255, ++ops == cut ? prefix * 16 : 4096);
    return ops == cut;
}
#ifdef G1_FREERTOS
static uint32_t plat_ticks24(void) { return 0; }
static void fs_checkpoint(void) {}
static void fs_erase_permission(void) {}
static void fs_timing(int erase, uint32_t elapsed) { (void)erase; (void)elapsed; }
#endif
#include "../app/g1fs.h"

static void vector(const char *text, unsigned size, const char *coded, unsigned bytes)
{
    uint8_t buf[32];
    assert(fs_pack((const uint8_t *)text, size, buf) == bytes && !memcmp(buf, coded, bytes));
    FsLz s = {0};
    for (unsigned i = 0; i < size; i++)
        assert(fs_lz_next(&s, (const uint8_t *)coded, bytes, size, buf+i, 1) == 1);
    assert(!memcmp(buf, text, size));
}
static void codec(void)
{
    vector("\0abc", 4, "\0\0abc", 5);
    vector("abababab", 8, "\4ab\1\x30", 5);
    vector("xxxxxxxxxxxxxxxxxxx", 19, "\2x\0\xf0", 4);
    uint8_t coded[2400], out[2100];
    assert(fs_unpack((uint8_t *)"\1\0\0", 3, out, 3));
    assert(fs_unpack((uint8_t *)"\x80" "a", 2, out, 1));
    assert(fs_unpack((uint8_t *)"\0ab", 3, out, 1));
    assert(fs_unpack((uint8_t *)"\2x\0", 3, out, 4));
    assert(fs_unpack((uint8_t *)"\2x\0\xf0", 4, out, 18));
    assert(!fs_unpack(NULL, 0, out, 0) && fs_unpack(coded, 1, out, 0));
    unsigned n = 0;
    for (unsigned i = 0; i < 2048; i++) {
        if (!(i % 8)) coded[n++] = 0;
        coded[n++] = (uint8_t)i;
    }
    /* Literal followed by an 18-byte match at distance 2048. */
    memcpy(coded+n, "\2Z\xff\xf7", 4);
    FsLz s = {0};
    for (unsigned i = 0; i < 2067; i += 13) {
        int k = fs_lz_next(&s, coded, n+4, 2067, out+i, 13);
        assert(k == (2067-i < 13 ? 2067-i : 13));
    }
    assert(out[2048] == 'Z' && !memcmp(out+2049, out+1, 18));
    memcpy(coded+n+2, "\0\xf8", 2);
    assert(fs_unpack(coded, n+4, out, 2067)); /* 2049 */
    uint32_t x = 1;
    for (unsigned i = 0; i < FS_CHUNK; i++) {
        x = x * 1664525u + 1013904223u;
        fs.raw[i] = x >> 24;
    }
    n = fs_pack(fs.raw, FS_CHUNK, coded);
    assert(n <= sizeof fs.coded && n > 7*FS_PAY);
    assert(!fs_unpack(coded, n, out, FS_CHUNK) && !memcmp(out, fs.raw, FS_CHUNK));
}

static uint8_t cat[13*221];
static int check(unsigned off, const uint8_t *p, unsigned n)
{
    return n != 221 || off >= sizeof cat || memcmp(cat+off, p, n);
}
static void append(uint8_t *p)
{
    assert(!fs_prepare_page(-1) && fs_append(p, -1));
}
static int save(FsName name, unsigned n)
{
    const uint8_t *p = (const uint8_t *)"abababab";
#ifdef G1_FREERTOS
    return fs_write_name(name, p, n);
#else
    FsSpan src[4] = {{p, n}};
    int status = fs_begin_name(name, src);
    if (status) return status;
    do status = fs_step(); while (status == FS_BUSY);
    return status;
#endif
}
static void seed(void)
{
    memset(flash, 255, sizeof flash);
    assert(!fs_mount() && !fs_open_sector(0, ++fs.high, 0));
    assert(rd32(flash+0x71014) == 0x5f2d5244); /* c4_vectors.py */
    /* Dead work records in sector zero force GC to move catalogue DATA. */
    assert(!save(fs.names[0], 7) && !save(fs.names[0], 8));
    uint8_t root[256], page[256];
    fs_record(root, FS_ROOT, 65535, 0, 0, 64+11*13);
    fs_set_entry(root, FS_CAT_NAME);
    root[32] = 13;
    for (unsigned i = 0; i < 13; i++) {
        uint8_t *d = root + 88 + 11*i;
        fs_putid(d, ++fs.high);
        d[8] = 221; d[9] = 0; d[10] = 1;
        fs_record(page, FS_DATA, 65535, fs.high, 0, 221);
        memset(cat+221*i, i, 221);
        memcpy(page+24, cat+221*i, 221);
        append(page);
    }
    fs_putid(root+8, ++fs.high);
    wr32(root+24, sizeof cat);
    wr32(root+28, crc32_of(cat, sizeof cat));
    append(root);
    assert(!fs_mount());
}
static void cuts(unsigned victim)
{
    memcpy(snapshot, flash, sizeof flash);
    ops = 0;
    assert(!fs_gc() && fs.wear[victim] == 1);
    unsigned total = ops;
    for (unsigned i = 1; i <= total; i++) for (prefix = 0; prefix <= 256; prefix += 16) {
        memcpy(flash, snapshot, sizeof flash);
        assert(!fs_mount());
        ops = 0; cut = i;
        assert(fs_gc() == FS_IO);
        cut = 0;
        assert(!fs_mount());
        if (fs.reclaim) assert(!fs_gc());
        assert(!fs_mount() && !fs.names[35] && fs_lookup(FS_CAT_NAME) == 64);
        assert(!fs_read_name(FS_CAT_NAME, check));
    }
    memcpy(flash, snapshot, sizeof flash);
    assert(!fs_mount());
}
static void corrupt(void)
{
    unsigned at = fs_address(fs.root[64]);
    uint8_t *p = flash + at;
    for (unsigned i = 0; i < 5; i++) {
        memcpy(flash, snapshot, sizeof flash);
        switch (i) {
        case 0: fs_set_entry(p, FS_CAT_NAME | FS_COMPRESSED); break;
        case 1: wr32(p+16, 1u << 16); break;
        case 2: memcpy(p+99, p+88, 11); break;
        case 3: p[4] = FS_DELETE; break;
        case 4: p = flash + 0x71000; wr32(p+4, 0x31504647); break;
        }
        wr32(p+20, fs_crc(p) ^ (i == 4 ? 0xa6b85d6fu : 0));
        assert(fs_mount());
    }
    memcpy(flash, snapshot, sizeof flash);
    p = flash+0x71100; /* obsolete DATA with valid GFP1 CRC */
    wr32(p+20, 0);
    wr32(p+20, ~crc32_run(~0x31504647u, p, 256));
    assert(fs_mount());
    memcpy(flash, snapshot, sizeof flash);
    assert(!fs_mount());
}
int main(int argc, char **argv)
{
    g1_first = 0x71;
    assert(FS_KEYS == 65 && FS_CAT_KEY == 64 && FS_CAT_NAME == fs_name_pack("catlog.g2", 0));
    codec();
    seed();
    if (argc == 2 && !strcmp(argv[1], "--flash"))
        return fwrite(flash, sizeof flash, 1, stdout) != 1;
    cuts(0);
    corrupt();
    assert(fs_publish_name(FS_CAT_NAME, -1) == FS_BAD && fs_publish_name(1, 64) == FS_BAD);
    assert(save(FS_CAT_NAME, 8) == FS_BAD);
    /* Concentrate more garbage in the sector holding the internal ROOT. */
    for (unsigned i = 0; i < 5; i++) assert(!save(fs.names[0], 4+i));
    cuts(1);
    for (unsigned i = 1; i <= 29; i++) assert(!fs_publish_name(FS_COMPRESSED | i, FS_WORK));
    assert(fs_publish_name(FS_COMPRESSED | 30, FS_WORK) == FS_BAD);
    assert(!fs_mount() && !fs_read_name(FS_CAT_NAME, check));
    for (unsigned i = 1; i <= 29; i++) assert(fs_lookup(i) == 34+i);
    puts("GFP2: vectors, streaming, profile isolation, sparse catalogue GC cuts and full cache OK");
    return 0;
}
