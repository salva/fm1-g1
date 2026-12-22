#pragma once
#include <stdint.h>

/* Validate the whole root before advertising its size, even if a host
 * would never request a fragment (notably a spurious zero-length file). */
static int mtp_valid_root(const uint8_t *r, unsigned k)
{
    unsigned parts = r[32], size = rd32(r + 24), total = 0;
    if (rd32(r) != FS_PAGE || parts > 15 ||
        rd32(r + 4) != (FS_ROOT | 0x100u | ((64u + 11u * parts) << 16)) ||
        fs_entry(r) != fs.names[k] || !fs_id(r + 8) ||
        !size || size > FS_MAX || rd32(r + 20) != fs_crc(r)) return 0;
    for (unsigned i = 0; i < parts; ++i) {
        const uint8_t *d = r + 88 + 11 * i;
        unsigned n = (rd32(d + 7) >> 8) & 65535u;
        if (!fs_id(d) || !n || n > FS_CHUNK || !d[10] || d[10] > 8) return 0;
        total += n;
    }
    return total == size;
}

/* Stage in idle codec scratch. Control sees the previous catalogue at
 * every checkpoint; the final copy never yields on this single CPU. */
static void mtp_refresh(void)
{
    enum { bytes = MTP_JOURNAL * sizeof(MtpEntry) };
#if G1_CATALOGUE
    _Static_assert(MTP_JOURNAL == FS_CAT_KEY && MTP_OBJECTS == CAT_OBJECTS, "CAT2 slots");
#else
    _Static_assert(MTP_JOURNAL == FS_KEYS, "journal slots");
#endif
    _Static_assert(bytes <= sizeof fs.raw, "MTP journal staging");
    memset(fs.raw, 0, bytes);
    for (unsigned k = 0; k < MTP_JOURNAL && !fs.blocked; ++k) {
        if (!fs.root[k]) continue;
        fs_checkpoint();
        const uint8_t *r = fs_at(fs.root[k]);
        if (!mtp_valid_root(r, k)) continue;
#if G1_CATALOGUE
        FsName name = fs_cat.name[k];
        if (!name || ((name ^ fs.names[k]) & ~FS_NAME_MASK)) continue;
#else
        FsName name = fs.names[k];
#endif
        MtpEntry entry = { fs_id(r + 8), rd32(r + 24), name & FS_NAME_MASK };
        memcpy(fs.raw + k * sizeof entry, &entry, sizeof entry);
    }
    if (fs.blocked) memset(mtp_catalog, 0, bytes);
    else memcpy(mtp_catalog, fs.raw, bytes);
}

#ifdef G1_EXTENTS
/* Boot only. The validated directory and its payloads stay mapped through
 * journal remounts. Pair logical CRC and size with the name for the UID. */
static void mtp_init_extents(void)
{
#if G1_CATALOGUE
    memset(mtp_catalog + MTP_JOURNAL, 0, sizeof(MtpEntry) * (MTP_OBJECTS - MTP_JOURNAL));
#endif
    if (fs_pins.count > MTP_EXTENTS) return;
    for (unsigned i = 0; i < fs_pins.count; ++i) {
        const uint8_t *e = fs_extent_entry(&fs_pins, i);
#if G1_CATALOGUE
        FsName name = fs_cat.name[MTP_JOURNAL + i];
        if (!name) continue;
#else
        FsName name = fs_id(e);
#endif
        mtp_catalog[MTP_JOURNAL + i] = (MtpEntry){
            fs_id(e + 16), rd32(e + 16), name & FS_NAME_MASK
        };
    }
    for (unsigned i = 0; i < FS_DRAWERS; ++i) {
        FsName name = fs_drawer_name(i);
        if (name) mtp_catalog[MTP_KEYS + i] = (MtpEntry){ FS_RESERVED, 0, name };
    }
}

/* Control only. Each GetObject starts at zero, including after cancel.
 * The packetizer drains one chunk before asking for the next. */
static int mtp_read_extent(unsigned key, unsigned offset, const uint8_t **data, unsigned *length)
{
    static uint8_t token[128];
    static unsigned next, active;
    const uint8_t *e = fs_extent_entry(&fs_pins, key - MTP_JOURNAL);
    const uint8_t *p = fs_pins.base + rd32(e + 8);
    unsigned left = mtp_catalog[key].size - offset;
    if (!(fs_id(e) & FS_COMPRESSED)) {
        *data = p + offset;
        *length = left;
        return 1;
    }
    unsigned bytes = rd32(e + 12);
#if G1_CATALOGUE
    if (!offset) {
        active = key;
        next = 0;
        memset(&fs_extent_lz, 0, sizeof fs_extent_lz);
    }
    if (active != key || next != offset) return -1;
    int n = fs_lz_next(&fs_extent_lz, p, bytes, mtp_catalog[key].size, token, sizeof token);
    if (n <= 0) return -1;
#else
    static unsigned cursor;
    if (!offset) {
        active = key;
        cursor = next = 0;
    }
    if (active != key || next != offset || cursor >= bytes) return -1;
    p += cursor;
    unsigned n = (*p & 127u) + 1;
    unsigned take = (*p & 128u) ? 2 : 1 + n;
    if (take > bytes - cursor || n > left || (take == bytes - cursor) != (n == left) ||
        fs_unpack(p, take, token, n)) return -1;
    cursor += take;
#endif
    next += n;
    *data = token;
    *length = n;
    return 1;
}
#endif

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
    if (!mtp_valid_root(r, k) || fs_id(r + 8) != storage.read.id ||
        size != mtp_catalog[k].size || at >= size || i >= r[32]) return;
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
        offset >= mtp_catalog[key].size) return -1;
#ifdef G1_EXTENTS
    if (key >= MTP_JOURNAL) return mtp_read_extent(key, offset, data, length);
#endif
    if (fs.blocked) return -1;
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
