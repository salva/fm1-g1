#pragma once
#include <stdint.h>
#include <string.h>

/* Single CPU, no checkpoint during publication. Called by Storage after a
 * mutation, or synchronously with exclusive ownership at boot/panel save. */
static void mtp_refresh(void)
{
    memset(mtp_catalog, 0, sizeof mtp_catalog);
    for (unsigned k = 0; k < MTP_KEYS && !fs.blocked; ++k) {
        if (!fs.root[k]) continue;
        const uint8_t *r = fs_at(fs.root[k]);
        if (r[4] != FS_ROOT) continue;
        mtp_catalog[k].id = fs_id(r + 8);
        mtp_catalog[k].size = rd32(r + 24);
    }
    if (fs.blocked) memset(mtp_catalog, 0, sizeof mtp_catalog);
}

/* Storage owns the codec and page scratch for exactly one fragment. The
 * rolling raw NOR views will be displaced by fs_find, even on the first
 * chunk. GC is free to relocate every page between requests. */
static void mtp_fetch(void)
{
    unsigned k = storage.read.key, i = storage.read.part, at = storage.read.offset;
    uint8_t *r = fs.page;
    storage.read.length = 0;
    if (fs.blocked || !fs.root[k]) return;
    memcpy(r, fs_at(fs.root[k]), 256);
    unsigned size = rd32(r + 24);
    if (r[4] != FS_ROOT || rd32(r + 16) >> 16 != k || fs_id(r + 8) != storage.read.id ||
        size != mtp_catalog[k].size || size > FS_MAX || at >= size ||
        r[32] > 15 || i >= r[32] || rd32(r + 4) >> 16 != 64u + 11u * r[32] ||
        rd32(r + 20) != fs_crc(r)) return;
    int n = fs_decode(k, r + 88 + 11 * i, at, 0, -1);
    if (n < 0 || fs.blocked || (unsigned)n > size - at) return;
    storage.read.crc = crc32_run(storage.read.crc, fs.raw, n);
    int last = i + 1 == r[32];
    if (last != (at + n == size) || (last && ~storage.read.crc != rd32(r + 28))) return;
    memcpy(storage.read.data, fs.raw, n);
    storage.read.length = n;
}

enum { MTP_IDLE, MTP_POSTED, MTP_READY, MTP_MORE };

/* Control owns phase. Dropping interest cannot release or overwrite a
 * posted request: work_busy stays true until storage_complete retires it. */
static void mtp_abort(void) { storage.read.phase = MTP_IDLE; }

static int mtp_read(unsigned key, uint64_t id, unsigned offset,
                    const uint8_t **data, unsigned *length)
{
    if (key >= MTP_KEYS || !id || mtp_catalog[key].id != id ||
        offset >= mtp_catalog[key].size || fs.blocked) return -1;
    if (storage.read.phase != MTP_IDLE) {
        if (key != storage.read.key || id != storage.read.id || offset != storage.read.offset)
            return -1;
        if (storage.read.phase == MTP_POSTED) return 0;
        if (storage.read.phase == MTP_READY) {
            unsigned n = storage.read.length;
            if (!n) { mtp_abort(); return -1; }
            *data = storage.read.data;
            *length = n;
            storage.read.offset += n;
            storage.read.part++;
            storage.read.phase = offset + n == mtp_catalog[key].size ? MTP_IDLE : MTP_MORE;
            return 1;
        }
    } else if (offset) return -1;
    if (storage.paused || work_busy() || project) return offset ? 0 : -2;
    if (storage.read.yield) return 0;
    if (!offset) {
        storage.read.id = id;
        storage.read.key = key;
        storage.read.offset = storage.read.part = 0;
        storage.read.crc = ~0u;
    }
    storage.read.phase = MTP_POSTED;
    storage.read.yield = 1;
    storage.op = WORK_MTP;
    g1_wake(G1_STORAGE);
    return 0;
}
