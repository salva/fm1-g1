/* Host only. Read a replayed K4 NOR and its matching decoded extents.
 * The old directory is used exactly once, at explicit import. */
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define G1_DYNAMIC 1
#define G1_EXTENTS 1
#include "../app/bytes.h"

static uint8_t flash[1048576], saved[1048576];
static uint32_t mapped[0x93000/4];
static unsigned programs, erases[256], cut, prefix;
static jmp_buf reset;
static const uint8_t *plat_data(unsigned off)
{
    assert((off >= 0x71000 && off < 0xe0000) || (off >= 0xe5000 && off < 0xff000));
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    assert(n == 256 && !(off & 255) && (off & 4095) != 3840 && ring_blank(plat_data(off), n));
    memcpy(flash + off, buf, ++programs == cut ? prefix : n);
    if (programs == cut) longjmp(reset, 1);
    return 0;
}
static int plat_data_erase(unsigned off)
{
    assert(!cut && !(off & 4095) && plat_data(off));
    memset(flash + off, 255, 4096);
    erases[off / 4096]++;
    return 0;
}
#include "../app/g1fs.h"
#include "../app/fs_extent.h"
#include "catalogue_graph.h"
#include "catalogue_tx.h"

static Catalogue current, next;
static FsName key;
static uint64_t revision;

/* Backing keys are never RAM slot numbers. The harness serializes edits
 * and holds the mapped extent lease until process exit. */
static int resolve(const Catalogue *c)
{
    if (cat_validate(c)) return FS_BAD;
    for (unsigned id = 1; id <= 169; id++) {
        uint64_t ref = cat_ref(c, id);
        if (!ref) continue;
        FsName backing;
        if (ref & FS_RESERVED) {
            uint64_t index = (ref ^ FS_RESERVED) - 1;
            if (index >= fs_pins.count) return FS_BAD;
            backing = fs_id(fs_extent_entry(&fs_pins, index));
        } else {
            unsigned k = fs_lookup(ref - 1);
            if (ref - 1 == key || k == FS_KEYS || !fs.root[k] ||
                fs_at(fs.root[k])[4] != FS_ROOT) return FS_BAD;
            backing = fs.names[k];
        }
        if ((cat_name(c, id) ^ backing) & ~FS_NAME_MASK) return FS_BAD;
    }
    return FS_OK;
}
static void reload(void)
{
    assert(!fs_mount() && !fs.reclaim);
    assert(!cat_load(key, current.bytes, &revision) && !resolve(&current));
}
static void seed(void)
{
    assert(fs_lookup(key) == FS_KEYS && fs_slot(key) < FS_KEYS);
    unsigned n = 0;
    for (unsigned i = 0; i < FS_DRAWERS; i++)
        assert(!cat_set(&next, ++n, fs_drawer_name(i), fs_parent(FS_KEYS + 64 + i), 0));
    for (unsigned i = 0; i < fs_pins.count; i++)
        assert(!cat_set(&next, ++n, fs_id(fs_extent_entry(&fs_pins, i)),
                        fs_parent(FS_KEYS + i), FS_RESERVED | (i + 1)));
    for (unsigned k = 0; k < FS_KEYS; k++)
        if (fs.root[k] && fs_at(fs.root[k])[4] == FS_ROOT)
            assert(!cat_set(&next, ++n, fs.names[k], fs_parent(k), (fs.names[k] & FS_NAME_MASK) + 1));
    assert(n == 104 && !resolve(&next));
    assert(!cat_commit(key, next.bytes, 0));
    reload();
    assert(!memcmp(&current, &next, sizeof next));
}
static void cuts(void)
{
    Catalogue old = current;
    next = old;
    assert(!cat_set(&next, 1, fs_name_pack("Songs", 0), 0, 0));
    assert(!cat_set(&next, 21, fs_name_pack("Alt", 0), 1, 0));
    assert(!resolve(&next));
    memcpy(saved, flash, sizeof flash);
    programs = 0;
    assert(cat_commit(key, next.bytes, revision-1) && !programs);
    assert(!cat_commit(key, next.bytes, revision));
    unsigned total = programs;
    assert(total == 3 || total == 4);
    for (cut = 1; cut <= total; cut++) for (prefix = 0; prefix <= 256; prefix++) {
        memcpy(flash, saved, sizeof flash);
        reload();
        programs = 0;
        if (!setjmp(reset)) {
            cat_commit(key, next.bytes, revision);
            assert(0);
        }
        reload();
        assert(!memcmp(&current, &old, sizeof old) || !memcmp(&current, &next, sizeof next));
    }
    cut = 0;
    memcpy(flash, saved, sizeof flash);
    reload();
    printf("%u interrupted page programs: only complete old or new trees\n", total * 257);
}
static void edits(unsigned count)
{
    programs = 0;
    for (unsigned i = 0; i < count; ++i) {
        while (fs_free() < FS_KEEP + FS_WORK_PAGES + 16) assert(fs_gc() == FS_OK);
        char text[12];
        snprintf(text, sizeof text, "D%07u", i);
        assert(!cat_set(&current, 1+i%21, fs_name_pack(text, 0), i%21 < 4 ? 0 : 4, 0));
        unsigned start = programs;
        assert(!cat_commit(key, current.bytes, revision));
        assert(programs-start == 2 || programs-start == 3);
        revision = fs_id(fs_at(fs.root[fs_lookup(key)]) + 8);
        if (!(i % 97)) {
            next = current;
            reload();
            assert(!memcmp(&current, &next, sizeof next));
        }
    }
    reload();
    unsigned lo = ~0u, hi = 0, sum = 0, live = 0;
    for (unsigned s = 0; s < FS_N; ++s) {
        unsigned n = erases[fs_sector(s)];
        sum += n;
        if (n < lo) lo = n;
        if (n > hi) hi = n;
        live += fs_bits(fs.live[s]);
    }
    printf("%u edits: %u programs, %u erases (%u..%u), %u live pages\n",
           count, programs, sum, lo, hi, live);
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(flash, 1, sizeof flash, f) == sizeof flash && getc(f) == EOF);
    fclose(f);
    f = fopen(argv[2], "rb");
    assert(f);
    unsigned n = fread(mapped, 1, sizeof mapped, f);
    assert(feof(f));
    fclose(f);
    g1_first = 0x71;
    key = fs_name_pack("catlog.g2", 0);
    assert(!fs_mount() && !fs.reclaim && !fs_extent_mount(&fs_pins, (const uint8_t *)mapped, n));
    seed();
    cuts();
    edits(12000);
}
