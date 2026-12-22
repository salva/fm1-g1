/* Offline cost experiment, NOT a directory implementation. Feed a copy of
 * the map-4 flash on stdin. All NOR operations target the RAM array below.
 * See docs/DRAWERS-rejected-overlay.md for the workload, proxies and limitations. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define G1_DYNAMIC 1
#include "../app/bytes.h"

static uint8_t initial[1048576], flash[1048576];
static unsigned programs, erased[256];
static const uint8_t *plat_data(unsigned off)
{
    assert((off >= 0x71000 && off < 0xe0000) || (off >= 0xe5000 && off < 0xff000));
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    assert(n == 256 && !(off % n) && off % 4096 != 3840 && ring_blank(plat_data(off), n));
    memcpy(flash + off, buf, n);
    ++programs;
    return 0;
}
static int plat_data_erase(unsigned off)
{
    assert(!(off % 4096) && plat_data(off));
    memset(flash + off, 255, 4096);
    ++erased[off / 4096];
    return 0;
}
#include "../app/g1fs.h"

static uint8_t table[234 * 25], readback[sizeof table];
static int collect(unsigned at, const uint8_t *p, unsigned n)
{
    assert(at + n <= sizeof readback);
    memcpy(readback + at, p, n);
    return 0;
}
static void run(unsigned count, unsigned group, unsigned stride, int compressed)
{
    memcpy(flash, initial, sizeof flash);
    assert(!fs_mount() && !fs.reclaim && fs.root[0]);
    for (unsigned k = 1; k < FS_KEYS; k++) assert(!fs.root[k]);
    uint8_t work[256];
    memcpy(work, fs_at(fs.root[0]), sizeof work);
    unsigned size = count * stride;
    FsName name = fs_name_pack("tree.bi", compressed);
    FsSpan src[4] = {{table, size}};
    for (unsigned i = 0; i < count; ++i) {
        char text[12];
        snprintf(text, sizeof text, "D%07u", i);
        uint8_t *entry = table + stride*i;
        fs_putid(entry, fs_name_pack(text, 0));
        if (stride == 8) {
            entry[6] = 22+i;
            entry[7] = 1;
        } else {
            fs_putid(entry+8, i+1);
            entry[16] = 1;
            fs_putid(entry+17, 0);
        }
    }
    memset(erased, 0, sizeof erased);
    programs = 0;
    for (unsigned i = 0; i < 12000; i++) {
        /* Largest table has four chunks: 4*8+1 plus 28+121 reserves. */
        while (fs_free() < 190) assert(fs_gc() == FS_OK);
        unsigned slot = i % count;
        if (group) {
            /* A clone has one independently live publication page; its
             * payload references the already-live work chunks. */
            assert(!fs_publish(1 + slot / group, FS_WORK));
        } else {
            char text[12];
            snprintf(text, sizeof text, "E%07u", i);
            uint8_t word[8];
            fs_putid(word, fs_name_pack(text, 0));
            memcpy(table + stride*slot, word, 6);
            assert(!fs_begin_name(name, src));
            while (fs.tx.busy) assert(fs_step() <= FS_BUSY);
        }
        if (!(i % 97)) assert(!fs_mount());
    }
    assert(!fs_mount() && !memcmp(work, fs_at(fs.root[0]), sizeof work));
    if (!group) {
        assert(!fs_read_name(name, collect) && !memcmp(table, readback, size));
    } else for (unsigned i = 0; i < count; i += group) assert(fs.root[1 + i/group]);
    unsigned lo = ~0u, hi = 0, total = 0, live = 0;
    for (unsigned s = 0; s < FS_N; s++) {
        unsigned e = erased[fs_sector(s)];
        total += e;
        if (e < lo) lo = e;
        if (e > hi) hi = e;
        live += fs_bits(fs.live[s]);
    }
    printf("%3u drawers, group %2u, stride %2u, codec %d: %u programs, %u erases (%u..%u), %u live pages\n",
           count, group, stride, compressed, programs, total, lo, hi, live);
}
int main(void)
{
    g1_first = 0x71;
    assert(fread(initial, 1, sizeof initial, stdin) == sizeof initial && getchar() == EOF);
    run(21, 1, 25, 0);
    run(21, 0, 8, 0);
    unsigned counts[] = {21, 36, 234};
    for (unsigned i = 0; i < 3; i++) {
        run(counts[i], 9, 25, 0);
        run(counts[i], 0, 25, 0);
        run(counts[i], 0, 25, 1);
    }
}
