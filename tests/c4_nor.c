/* Exercise real imported C4 projects with interrupts at NOR boundaries. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define G1_DYNAMIC 1
#define G1_FREERTOS 1
#include "../app/bytes.h"

static uint8_t flash[1048576], snapshot[1048576];
static uint32_t volume[65536];
static unsigned floor_off, ops, cut, prefix, erases[256];
static const uint8_t *plat_data(unsigned off)
{
    assert((off >= floor_off && off < 0xe0000) || (off >= 0xe5000 && off < 0xff000));
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    assert(n == 256 && !(off & 255) && off % 4096 != 3840 && ring_blank(plat_data(off), n));
    memcpy(flash + off, buf, ++ops == cut ? prefix : n);
    return ops == cut;
}
static int plat_data_erase(unsigned off)
{
    assert(!(off & 4095) && plat_data(off));
    erases[off/4096]++;
    memset(flash + off, 255, ++ops == cut ? prefix*16 : 4096);
    return ops == cut;
}
static uint32_t plat_ticks24(void) { return 0; }
static void fs_checkpoint(void) {}
static void fs_erase_permission(void) {}
static void fs_timing(int erase, uint32_t elapsed) { (void)erase; (void)elapsed; }
#include "../app/g1fs.h"
#include "../app/fs_extent.h"

static uint8_t before[FS_MAX], after[FS_MAX], buf[FS_MAX];
static unsigned size;
static int collect(unsigned at, const uint8_t *p, unsigned n)
{
    assert(at+n <= sizeof buf);
    memcpy(buf+at, p, n);
    return 0;
}
static void mount(void)
{
    assert(!fs_mount());
    if (fs.reclaim) assert(!fs_gc());
    assert(!fs_catalogue_mount());
}
static void save(void) { (void)fs_write(FS_WORK, after, size); }
static void gc(void) { (void)fs_gc(); }
/* On remount dynamic RAM slots can move. Compare by physical identity,
 * including the catalogue and tombstones, not by cache position. */
static struct {
    FsName name;
    unsigned kind, length;
    uint8_t bytes[FS_MAX];
} saved[FS_KEYS];
static void survivors(int capture)
{
    unsigned count = 0, expected = 0;
    for (unsigned k = 1; k < FS_KEYS; ++k) {
        if (fs.root[k]) ++count;
        if (capture) saved[k].name = fs.root[k] ? fs.names[k] : 0;
        if (!saved[k].name) continue;
        ++expected;
        unsigned slot = fs_lookup(saved[k].name);
        assert(slot < FS_KEYS && fs.root[slot] && fs.names[slot] == saved[k].name);
        const uint8_t *r = fs_at(fs.root[slot]);
        unsigned n = r[4] == FS_ROOT ? rd32(r+24) : 0;
        if (n) assert(!fs_read(slot,collect,0,-1));
        if (capture) {
            saved[k].kind = r[4];
            saved[k].length = n;
            memcpy(saved[k].bytes, buf, n);
        } else {
            assert(saved[k].kind == r[4] && saved[k].length == n);
            assert(!memcmp(saved[k].bytes,buf,n));
        }
    }
    assert(count == expected);
}
static void cuts(void (*operation)(void))
{
    survivors(1);
    memcpy(snapshot, flash, sizeof flash);
    ops = 0;
    operation();
    unsigned count = ops;
    assert(count && !fs.blocked);
    for (unsigned i = 1; i <= count; ++i) {
        for (prefix = 0; prefix <= 256; ++prefix) {
            memcpy(flash, snapshot, sizeof flash);
            mount();
            ops = 0;
            cut = i;
            operation();
            assert(ops == cut);
            cut = 0;
            mount();
            assert(rd32(fs_at(fs.root[FS_WORK])+24) == size);
            assert(!fs_read(FS_WORK, collect, 0, -1));
            assert(!memcmp(buf,before,size) || (operation == save && !memcmp(buf,after,size)));
            survivors(0);
        }
    }
    printf("%u interruption points; ", count*257);
    memcpy(flash, snapshot, sizeof flash);
    mount();
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    g1_first = strtoul(argv[2], NULL, 0);
    floor_off = g1_first*4096;
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(flash,1,sizeof flash,f) == sizeof flash && fgetc(f) == EOF);
    fclose(f);
    unsigned n = fread(volume,1,sizeof volume,stdin);
    for (unsigned k = 0; k < 35; ++k) fs.names[k] = fs_legacy_entry(k);
    assert(feof(stdin) && !fs_extent_mount(&fs_pins,(uint8_t *)volume,n));
    mount();
    size = rd32(fs_at(fs.root[FS_WORK])+24);
    assert(size > 24 && size <= sizeof buf && !fs_read(FS_WORK,collect,0,-1));
    memcpy(before,buf,size);
    memcpy(after,buf,size);
    after[20] ^= 1;
    cuts(save);
    unsigned slot = 1;
    while (slot <= 32 && fs.root[slot]) slot++;
    assert(slot <= 32);
    for (unsigned i = 0; i < 32; ++i) assert(!fs_publish(slot,FS_WORK));
    assert(!fs_publish(slot,-1));
    mount();
    cuts(gc);
    survivors(1);
    unsigned rng = 101;
    for (unsigned i = 0; i < 256; ++i) {
        unsigned len = (1 + i%14)*FS_CHUNK + (i%3) - 1;
        for (unsigned j = 0; j < len; ++j) {
            rng = rng*1664525u + 1013904223u;
            after[j] = i%2 ? rng >> 24 : (j/80 + i);
        }
        assert(!fs_write(FS_WORK,after,len));
        while (fs_free() <= FS_KEEP + FS_WORK_PAGES + 16) {
            assert(!fs_gc());
            mount();
            survivors(0);
            assert(rd32(fs_at(fs.root[FS_WORK])+24) == len);
            assert(!fs_read(FS_WORK,collect,0,-1) && !memcmp(buf,after,len));
        }
    }
    assert(!fs_write(FS_WORK,before,size));
    memset(erases,0,sizeof erases);
    ops = 0;
    for (unsigned i = 0; i < 12000; ++i) {
        while (fs_free() <= FS_KEEP + FS_WORK_PAGES + 16) assert(!fs_gc());
        assert(!fs_publish(slot, (i & 1) ? -1 : FS_WORK));
        if (!(i % 100)) mount();
    }
    mount();
    assert(!fs_read(FS_WORK,collect,0,-1) && !memcmp(before,buf,size));
    unsigned peak = 0, total = 0;
    for (unsigned i = 0; i < 256; ++i) {
        if (erases[i] > peak) peak = erases[i];
        total += erases[i];
    }
    assert(total);
    FILE *out = fopen("post-gc.bin","wbx");
    assert(out && fwrite(flash,1,sizeof flash,out) == sizeof flash && !fclose(out));
    printf("12000 clone/delete operations, %u erases (peak %u per sector)\n",total,peak);
}
