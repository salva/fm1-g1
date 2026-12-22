/* Standalone NOR model. Inject reset after arbitrary partial page/sector operations. */
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../app/bytes.h"
static uint8_t flash[1048576], checkpoint[1048576], data[24576];
static unsigned ops, cut, prefix, erases[256];
#ifdef G1_FREERTOS
static void check_io(int erase);
static uint32_t ticks;
static uint32_t plat_ticks24(void) { return ticks; }
#define US(t) ((t) / 24u)
#endif
static jmp_buf power;
static const uint8_t *plat_data(unsigned off)
{
#ifdef G1_LIBRARY
    assert((off >= 0x97000 && off < 0xe0000) || (off >= 0xe5000 && off < 0xfc000));
#else
    assert(off >= 0xA3000 && off < 0xC8000);
#endif
    return flash + off;
}
static int plat_data_write(unsigned off, const void *buf, unsigned n)
{
    const uint8_t *src = buf;
    assert(n == 256 && off % 256 == 0 && off % 4096 != 3840 && ring_blank(plat_data(off), n));
#ifdef G1_FREERTOS
    check_io(0);
    ticks += 24u * 310;
#endif
    ++ops;
    for (unsigned i = 0; i < n && (cut != ops || i < prefix); i++) flash[off+i] &= src[i];
    if (ops == cut) longjmp(power, 1);
    return 0;
}
static int plat_data_erase(unsigned off)
{
    assert(plat_data(off) && off % 4096 == 0);
#ifdef G1_FREERTOS
    check_io(1);
    ticks += 24u * 38000;
#endif
    erases[off / 4096]++;
    ++ops; memset(flash + off, 255, ops == cut ? prefix * 16 : 4096);
    if (ops == cut) longjmp(power, 1);
    return 0;
}
#include "../app/g1fs.h"
static uint8_t result[FS_MAX];
static int collect(unsigned at, const uint8_t *p, unsigned n) { memcpy(result + at, p, n); return 0; }
static void put(unsigned k, unsigned n)
{
#ifdef G1_FREERTOS
    assert(!fs_write(k, data, n));
#else
    FsSpan src[4] = {{data, n}};
    assert(!fs_begin(k, src));
    while (fs.tx.busy) assert(fs_step() <= FS_BUSY);
#endif
    k = fs_lookup(fs_default_name(k));
    assert(!fs_read(k, collect, 0, -1) && !memcmp(data, result, n));
    assert(rd32(fs_at(fs.root[k]) + 28) == crc32_of(data, n));
}
static void change(void) { put(0, sizeof data); }
static void recycle(void) { assert(fs_gc() == FS_OK); }
static void fault_test(void (*fn)(void))
{
    memcpy(checkpoint, flash, sizeof flash);
    ops = 0; fn();
    volatile unsigned total = ops;
    for (cut = 1; cut <= total; cut++) for (prefix = 0; prefix <= 256; prefix += 64) {
        memcpy(flash, checkpoint, sizeof flash);
        assert(!fs_mount()); ops = 0;
        if (!setjmp(power)) fn();
        assert(!fs_mount());
        unsigned save = cut; cut = 0;
        if (fs.reclaim) assert(!fs_gc());
        assert(!fs_mount());
        assert(!fs_read(0, collect, 0, -1));
        assert(result[0] == 17 || result[0] == data[0]);
        assert(!memcmp(result + 1, data + 1, sizeof data - 1));
        assert(!fs_read(1, collect, 0, -1) && result[0] == 17);
        cut = save;
    }
    cut = 0;
    memcpy(flash, checkpoint, sizeof flash); assert(!fs_mount());
}
#ifdef G1_FREERTOS
/* Inject a render during Control's comparison, after the worker sleeps. */
static int compare_irq(const void *, const void *, size_t);
#define memcmp compare_irq
#include "storage.h"
#undef memcmp
static unsigned inject;
static int compare_irq(const void *a, const void *b, size_t n)
{
    if (inject && storage.done && b == work_image.state) {
        --inject;
        ++pf_blocks;
    }
    return memcmp(a, b, n);
}
static void completion_test(void)
{
    /* retry_test ended with a successful collection on the dense volume. */
    assert(storage.free < FS_KEEP + FS_WORK_PAGES && dirty);
    assert(storage.erase_max_us == 38000 && storage.program_max_us == 310);
    quiet = 1;
    now += 16;
    work_service();
    assert(posted && storage.op == WORK_SAVE);
    run_job();

    memset(flash, 255, sizeof flash);
    ticks = UINT32_MAX - 100;
    work_boot(0);
    assert(storage.program_max_us == 310 && !storage.erase_max_us);
    for (unsigned copy = 0; copy <= 1; ++copy) {
        unsigned saved = acks;
        dirty = asked = 1;
        state_bytes[0]++;
        if (copy) {
            project = 1;
            assert(!project_submit(WORK_COPY));
        } else {
            now += 16;
            work_service();
        }
        assert(posted);
        worker = 1;
        between = passes = 0;
        if (!setjmp(blocked)) g1_storage_task(NULL);
        worker = 0;
        assert(storage.done && storage.durable);
        unsigned writes = ops;
        interrupted = 1; /* any recapture would consume this */
        inject = 2;
        for (unsigned i = 0; i < 2; ++i) {
            now += 16;
            work_service();
            assert(storage.done && work_busy() && !posted && dirty && acks == saved);
        }
        if (copy) song[0]++;
        now += 16;
        work_service();
        assert(!work_busy() && !posted && interrupted && ops == writes && !inject);
        assert(copy ? (dirty && saved == acks && project_exists(1)) :
                      (!dirty && saved + 1 == acks));
        interrupted = 0;
    }
    puts("Storage: GC admission turn, flash timing and interrupted SAVE/COPY comparisons OK");
}
#endif
int main(void)
{
    memset(flash, 255, sizeof flash);
    for (unsigned i = 1; i < 28; i++) {
        fs_header(i, i, 0);
        wr32(fs.page + 20, fs_crc(fs.page));
        memcpy(flash + fs_sector(i)*4096, fs.page, i);
        assert(!fs_mount() && !ops && fs_free() == (FS_N-i)*14 && fs_capacity() == FS_N-i);
    }
    flash[fs_sector(1)*4096+256] = 0;
    assert(fs_mount() && !ops);
    memset(flash, 255, sizeof flash);
#ifdef G1_LIBRARY
    flash[0xd2000] = flash[0xe9fff] = 0;
    assert(!fs_mount() && fs_capacity() == 94 && fs_free() == 94*14);
    for (unsigned s = 0; s < FS_N; s++) {
        assert(fs_sector(s) == 0xd2 || fs_sector(s) == 0xe9 ? fs.used[s] == 14 : !fs.used[s]);
        for (unsigned j = 0; j < s; j++) assert(fs_sector(s) != fs_sector(j));
    }
    flash[0xd2000] = flash[0xe9fff] = 255;
#endif
    flash[FS_BASE+1000] = 3;
    assert(fs_mount() && !ops);
    flash[FS_BASE+1000] = 255;
    assert(!fs_mount());
    for (unsigned i = 0; i < sizeof data; i++) data[i] = (uint8_t)(i + 17);
    put(0, sizeof data);
    unsigned n = ops;
    put(0, sizeof data); assert(ops == n);
    assert(!fs_publish(1, 0));
    data[0] = 99;
    fault_test(change); change();
    assert(!fs_read(1, collect, 0, -1) && result[0] == 17);
    for (unsigned i = 0; i < 10; i++) { data[0]++; change(); }
    for (unsigned s = 0; s < FS_N; s++) if (!fs.ready[s]) assert(!fs_open_sector(s, ++fs.high, 0));
    fault_test(recycle);
    assert(!fs_publish(1, -1));
    put(FS_SAMPLES, 1000);
    assert(fs_at(fs.root[fs_lookup(fs_default_name(FS_SAMPLES))])[98] == 5);
    memset(data, 0, sizeof data);
    for (unsigned i = 0; i < 12000; i++) {
        if (fs_free() < 165) recycle();
        wr32(data, i); put(0, 256);
        if (!(i % 97)) assert(!fs_mount());
    }
    assert(!fs_mount() && fs_at(fs.root[1])[4] == FS_DELETE);
    char text[12];
    FsName mix = fs_name_pack("Mix_2026.G1", 0), flagged = mix | FS_COMPRESSED | FS_RAM_EXEC;
    assert(mix == UINT64_C(0xda1ef7d77fd8267));
    assert(fs_name_text(flagged, text) && !strcmp(text, "Mix_2026.G1"));
    assert(!fs_name_pack("123456789", 0) && !fs_name_pack("x.abc", 0));
    assert(!fs_name_pack("x/y", 0) && !fs_name_pack(".ab", 0));
    assert(!fs_name_text(1 | (1u << 12), text));
    assert(fs_publish_name(flagged | FS_CONTIGUOUS, FS_WORK) == FS_BAD);
    assert(fs_publish_name(flagged | FS_RESERVED, FS_WORK) == FS_BAD);
    assert(!fs_publish_name(mix | FS_COMPRESSED, FS_WORK));
    assert(!fs_publish_name(flagged, FS_WORK));
    assert(!fs_mount() && fs.names[fs_lookup(mix)] == flagged);
    assert(!fs_read_name(mix, collect) && rd32(result) == 11999);
    assert(!fs_publish_name(mix, -1) && !fs_mount());
    assert(fs_read_name(flagged, collect));
    /* A raw-to-compressed rewrite of the same identity must not reuse
     * incompatible descriptors. Toggling only execution changes the root. */
    for (unsigned flags = 0; flags < 4; ++flags) {
        while (fs_free() < FS_KEEP + FS_WORK_PAGES + 9) recycle();
        FsName name = mix | ((FsName)flags << 60);
#ifdef G1_FREERTOS
        assert(!fs_write_name(name, data, 256));
#else
        FsSpan src[4] = {{data, 256}};
        assert(!fs_begin_name(name, src));
        while (fs.tx.busy) assert(fs_step() <= FS_BUSY);
#endif
        assert(!fs_mount() && fs.names[fs_lookup(mix)] == name);
        assert(!fs_read_name(mix, collect) && !memcmp(data, result, 256));
    }
    assert(!fs_read(0, collect, 0, -1) && rd32(result) == 11999);
    unsigned lo = ~0u, hi = 0, sum = 0;
    for (unsigned i = 0; i < FS_N; i++) {
        unsigned e = fs.wear[i]; sum += e;
        if (e < lo) lo = e;
        if (e > hi) hi = e;
    }
    printf("G1FS: cuts, shared roots, raw banks, 12000 saves; wear %u..%u, total %u\n", lo, hi, sum);
    assert(hi * FS_N * 2 <= 3 * sum);
    memset(flash, 255, sizeof flash);
    assert(!fs_mount());
    put(0, 256);
    for (unsigned i = 1; i <= 29; ++i)
        assert(!fs_publish_name(FS_COMPRESSED | i, FS_WORK));
    assert(!fs_publish_name(2, -1));
    assert(!fs_mount() && fs_read_name(2, collect));
    assert(fs_publish_name(FS_COMPRESSED | 30, FS_WORK) == FS_BAD);
    for (unsigned i = 1; i <= 29; ++i)
        if (i != 2) assert(!fs_read_name(i, collect) && rd32(result) == 11999);
#ifdef G1_FREERTOS
    /* Simulate a full journal: a flag-only update still needs a root.
     * The old compressed work uses one page, its raw replacement two. */
    for (unsigned s = 0; s < FS_N && fs_free() > FS_KEEP; ++s)
        while (fs.used[s] < 14 && fs_free() > FS_KEEP) ++fs.used[s];
    unsigned before = ops;
    FsName work = fs.names[FS_WORK];
    assert(fs_free() == FS_KEEP && !fs_write_name(work, data, 256));
    assert(fs_write_name(work | FS_RAM_EXEC, data, 256) == FS_SPACE);
    fs.used[0] -= 2;
    assert(fs_write_name(work & ~FS_COMPRESSED, data, 256) == FS_SPACE);
    assert(ops == before && !fs.blocked);
    storage_test();
    completion_test();
#endif
    return 0;
}
