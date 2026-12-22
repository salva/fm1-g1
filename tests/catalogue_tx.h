/* Host pilot, included after non-RTOS G1FS. One owner, mounted volume.
 * The opaque image is a normal GFP1 file with finer sharing than fs_step. */
#pragma once

enum { CAT_TX_PARTS = 13, CAT_TX_STRIDE = 221, CAT_TX_SIZE = 2873 };
_Static_assert(CAT_TX_PARTS * CAT_TX_STRIDE == CAT_TX_SIZE &&
               CAT_TX_STRIDE <= FS_PAY && 88 + 11 * CAT_TX_PARTS <= 256, "catalogue geometry");

static unsigned cat_tx_slot(FsName key)
{
    if (fs.blocked || fs.reclaim || fs.tx.busy || !fs.names[0] ||
        (key & ~FS_NAME_MASK)) return FS_KEYS;
    return fs_slot(key);
}

/* Validate even on a no-op. A generic GFP1 file of the right total size
 * need not have thirteen independently replaceable single-page fragments. */
static int cat_tx_snapshot(unsigned k, FsName key, uint8_t r[256],
                           uint8_t *out, const uint8_t *candidate, unsigned *changed)
{
    if (k >= FS_KEYS || !fs.root[k] || fs.names[k] != key) return FS_BAD;
    uint32_t crc = 0xffffffffu;
    memcpy(r, fs_at(fs.root[k]), 256);
    uint64_t revision = fs_id(r + 8);
    if (rd32(r) != FS_PAGE || r[4] != FS_ROOT || r[5] != 1 ||
        rd32(r + 4) >> 16 != 64 + 11 * CAT_TX_PARTS || !revision || revision > fs.high ||
        rd32(r + 16) != 0xffff0000u || fs_entry(r) != key || fs_crc(r) != rd32(r + 20) ||
        rd32(r + 24) != CAT_TX_SIZE || r[32] != CAT_TX_PARTS) return FS_BAD;
    for (unsigned i = 0; i < CAT_TX_PARTS; ++i) {
        const uint8_t *d = r + 88 + 11 * i;
        uint16_t pos[8];
        if (!fs_id(d) || fs_id(d) >= revision || d[8] != CAT_TX_STRIDE || d[9] || d[10] != 1)
            return FS_BAD;
        for (unsigned j = 0; j < i; ++j)
            if (fs_id(r + 88 + 11 * j) == fs_id(d)) return FS_BAD;
        if (fs_find(d, pos, -1)) return FS_BAD;
        const uint8_t *p = fs_at(pos[0]);
        if (rd32(p) != FS_PAGE || p[5] != 1 || rd32(p + 4) >> 16 != CAT_TX_STRIDE ||
            rd32(p + 16) != 0xffff0000u || fs_crc(p) != rd32(p + 20)) return FS_BAD;
        unsigned off = i * CAT_TX_STRIDE;
        crc = crc32_run(crc, p + 24, CAT_TX_STRIDE);
        if (out) memcpy(out + off, p + 24, CAT_TX_STRIDE);
        if (candidate && memcmp(candidate + off, p + 24, CAT_TX_STRIDE))
            *changed |= 1u << i;
    }
    return !fs.blocked && ~crc == rd32(r + 28) ? FS_OK : FS_BAD;
}

/* Decode into the caller's unpublished buffer. Only publish on success. */
static int cat_load(FsName key, uint8_t *bytes, uint64_t *revision)
{
    uint8_t root[256];
    if (!bytes || !revision || cat_tx_snapshot(cat_tx_slot(key), key, root, bytes, NULL, NULL))
        return FS_BAD;
    *revision = fs_id(root + 8);
    return FS_OK;
}

static int cat_commit(FsName key, const uint8_t *bytes, uint64_t expected)
{
    unsigned k = cat_tx_slot(key);
    uint8_t root[256];
    unsigned changed = 0;
    if (!bytes || k >= FS_KEYS) return FS_BAD;
    if (!expected) {
        if (fs.root[k]) return FS_BAD; /* includes DELETE */
        changed = (1u << CAT_TX_PARTS) - 1;
    } else if (cat_tx_snapshot(k, key, root, NULL, bytes, &changed) || fs_id(root + 8) != expected) {
        return FS_BAD;
    }

    if (!changed) return FS_OK;

    /* As in fs_admit, count the old live set plus the complete append.
     * Reserve IDs for lazy sector headers as well as records. */
    unsigned need = fs_bits(changed) + 1, live = 0;
    if (fs.high > UINT64_MAX - 4096 - 2 * need) return FS_BAD;
    if (fs_free() < need + FS_KEEP + FS_WORK_PAGES) return FS_SPACE;
    if (fs_mark(-1) || fs.blocked) return fs_fail();
    for (unsigned s = 0; s < FS_N; ++s) live += fs_bits(fs.live[s]);
    if (live + need + FS_WORK_PAGES > 10 * fs_capacity()) return FS_SPACE;

    fs_record(fs.publication, FS_ROOT, k, 0, 0, 64);
    fs_set_entry(fs.publication, key);
    for (unsigned i = 0; i < CAT_TX_PARTS; ++i) {
        uint8_t *d = fs.publication + 88 + 11 * i;
        if (!(changed & (1u << i))) {
            memcpy(d, root + 88 + 11 * i, 11);
            continue;
        }
        if (fs_prepare_page(-1)) return fs_fail();
        fs_putid(d, ++fs.high);
        d[8] = CAT_TX_STRIDE; d[9] = 0; d[10] = 1;
        fs_record(fs.page, FS_DATA, 65535, fs.high, 0, CAT_TX_STRIDE);
        memcpy(fs.page + 24, bytes + i * CAT_TX_STRIDE, CAT_TX_STRIDE);
        if (!fs_append(fs.page, -1)) return fs_fail();
    }
    if (fs_prepare_page(-1)) return fs_fail();
    return fs_commit(k, CAT_TX_SIZE, crc32_run(0xffffffffu, bytes, CAT_TX_SIZE), CAT_TX_PARTS);
}
