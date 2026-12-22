/* Map 4 NOR with rolling raw views, real Storage task and Control scans. */
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../app/bytes.h"

#define G1_MTP 1
#include "../app/mtp.h"
#define G1_FREERTOS 1
#define G1_DYNAMIC 1
#define G1_SYSTEM 1
#define SYS_FILES 3
#define SYS_SIZE 1024
#define SYS_DIRECTORY_CRC 0
#define SYS_TRANSPORT 1
#define SYS_BUTTONS 2
#define SYS_POLICY 3
#define SYS_TRANSPORT_SIZE 1
#define SYS_BUTTONS_SIZE 1
#define SYS_POLICY_SIZE 1
#define SYS_ART_SIZE 1
const uint8_t _g1_system[SYS_SIZE] = {0};
void (*g_poll_fn)(void);

static uint8_t flash[1048576], unmapped[4096];
static unsigned ops;
static MtpEntry prior[MTP_KEYS];
static unsigned watching;
static void check_io(int erase);
#define US(t) (t)
static uint32_t plat_ticks24(void) { return 0; }
static const uint8_t *plat_data(unsigned off)
{
    assert(off < sizeof flash);
    return off < 0x93000 ? unmapped : flash + off;
}
static int st_read(unsigned off, void *p, unsigned n)
{
    if (watching) {
        assert(!memcmp(prior, mtp_catalog, sizeof prior));
        ++watching;
    }
    assert(off + n <= sizeof flash);
    memcpy(p, flash + off, n);
    return 0;
}
static int plat_data_write(unsigned off, const void *p, unsigned n)
{
    check_io(0);
    assert(n == 256 && !(off % n) && ring_blank(flash + off, n));
    memcpy(flash + off, p, n);
    ++ops;
    return 0;
}
static int plat_data_erase(unsigned off)
{
    check_io(1);
    memset(flash + off, 255, 4096);
    ++ops;
    return 0;
}
#include "../app/g1fs.h"
static uint8_t result[FS_MAX];
static int collect(unsigned at, const uint8_t *p, unsigned n)
{
    memcpy(result + at, p, n);
    return 0;
}
#include "storage.h"

static const uint8_t *chunk;
static unsigned length;
static int read_at(unsigned k, unsigned at)
{
    return mtp_read(k, mtp_catalog[k].id, at, &chunk, &length);
}
static int fetch(unsigned k, unsigned at)
{
    now += 16;
    work_service();
    assert(!read_at(k, at) && posted && storage.op == WORK_MTP);
    assert(!read_at(k, at));
    unsigned before = ops;
    run_job();
    int rc = read_at(k, at);
    assert((rc < 0 || passes) && ops == before);
    return rc;
}

int main(void)
{
    uint8_t src[2*MTP_CHUNK + 1];
    for (unsigned i = 0; i < sizeof src; i++) src[i] = (uint8_t)i;
    memset(flash, 255, sizeof flash);
    g1_first = 0x6d;
    assert(!fs_mount() && fs_io.raw);
    fs.high = (uint64_t)5 << 32;
    assert(work_capture());
    assert(!fs_write(0, (const uint8_t *)&work_image, storage.size));
    assert(!fs_publish(32, 0));
    assert(!fs_write(34, src, sizeof src));
    work_boot(0);
    assert(fs_io.raw && mtp_catalog[32].id && !mtp_catalog[1].id);
    uint64_t id = mtp_catalog[34].id;
    assert(id >> 32 && mtp_catalog[34].size == sizeof src);
    assert(mtp_read(34, (uint32_t)id, 0, &chunk, &length) == -1);
    assert(read_at(34, 1) == -1);
    for (unsigned i = 1; i <= 8; ++i) assert(!fs_write(FS_SETTINGS, src, i));
    mtp_refresh();
    assert(mtp_catalog[FS_SETTINGS].size == 8);

    /* A reset before dispatch or after worker completion can't reuse op. */
    storage_pause(1);
    assert(read_at(34, 0) == -2);
    storage_pause(0);
    project = 1;
    assert(read_at(34, 0) == -2);
    project = 0;
    storage.reclaim = 1;
    assert(read_at(34, 0) == -2);
    storage.reclaim = 0;
    assert(!read_at(34, 0) && posted);
    mtp_abort();
    assert(read_at(0, 0) == -2);
    run_worker();
    mtp_abort();
    assert(read_at(0, 0) == -2);
    work_service();
    assert(!read_at(0, 0) && !posted);
    dirty = asked = 1;
    state_bytes[0]++;
    now += 16;
    work_service();
    assert(storage.op == WORK_SAVE && read_at(0, 0) == -2);
    run_job();
    assert(acks == 1 && !dirty);

    /* Preserve a failed image, save token and pending GC admission. */
    work_pending = 2;
    storage.stalled = storage.after_gc = storage.durable = 1;
    uint32_t saved = crc32_of((const uint8_t *)&work_image, sizeof work_image);
    assert(!read_at(34, 0) && posted);
    run_job();
    assert(work_pending == 2 && storage.stalled && storage.after_gc && acks == 1);
    assert(saved == crc32_of((const uint8_t *)&work_image, sizeof work_image));
    assert(read_at(34, 0) == 1 && length == MTP_CHUNK);
    work_pending = storage.stalled = 0;
    storage_post(WORK_GC, 0);
    run_job();
    assert(storage.status == FS_OK && mtp_catalog[34].id == id);
    assert(!memcmp(chunk, src, MTP_CHUNK));
    assert(fetch(34, MTP_CHUNK) == 1 && length == MTP_CHUNK);
    assert(!memcmp(chunk, src + MTP_CHUNK, length));
    assert(fetch(34, 2*MTP_CHUNK) == 1 && length == 1 && *chunk == src[sizeof src-1]);

    assert(fetch(32, 0) == 1);
    project = 32;
    assert(!project_submit(WORK_DELETE));
    memcpy(prior, mtp_catalog, sizeof prior);
    watching = 1;
    run_job();
    assert(watching > 1);
    watching = 0;
    assert(!mtp_catalog[32].id && read_at(32, length) == -1);
    mtp_abort();
    assert(fetch(FS_SETTINGS, 0) == 1 && length == 8 && !memcmp(chunk, src, 8));
    uint16_t pos[8];
    memcpy(fs.page, fs_at(fs.root[FS_SETTINGS]), 256);
    assert(!fs_find(fs.page + 88, pos, -1));
    flash[fs_address(pos[0]) + 24] ^= 1;
    assert(fetch(FS_SETTINGS, 0) == -1); /* CRC before final bytes */
    uint8_t *root = flash + fs_address(fs.root[34]);
    root[12] ^= 1;
    wr32(root + 20, fs_crc(root));
    assert(fetch(34, 0) == -1); /* full id, even with valid page CRC */
    root[12] ^= 1;
    uint8_t original[256];
    memcpy(original, root, sizeof original);
    wr32(original + 20, fs_crc(original));
    /* Mutate the indexed NOR page, including malformed but CRC-valid roots. */
    static const struct { unsigned off, value; } bad[] = {
        {24, 0}, {24, sizeof src - 1}, {24, FS_MAX + 1}, {0, 0},
        {4, FS_DELETE}, {5, 2}, {6, 64}, {16, 1}, {18, 33}, {20, 0},
        {32, 0}, {32, 16}, {96, 0}, {98, 9}, {98, 0}
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        memcpy(root, original, sizeof original);
        unsigned off = bad[i].off;
        if (off == 24) wr32(root + off, bad[i].value);
        else if (off == 20) root[off] ^= 1;
        else root[off] = bad[i].value;
        if (off != 20) wr32(root + 20, fs_crc(root));
        mtp_refresh();
        assert(!mtp_catalog[34].id && !mtp_catalog[34].size && mtp_catalog[0].id);
        assert(mtp_read(34, id, 0, &chunk, &length) == -1 && !posted);
    }
    memcpy(root, original, sizeof original);
    mtp_refresh();
    assert(mtp_catalog[34].id == id && fetch(34, 0) == 1);
    work_boot(1);
    assert(!mtp_catalog[0].id && !mtp_catalog[34].id);
    puts("MTP Storage: raw GFP1, GC, priority, cancellation, stale roots and corruption OK");
}
