/* G1FS. Included once by the platform unity build, or by the NOR
 * fault harness. Single owner (boot, then Storage). Flash pointers are read-only.
 * Dependencies: plat_data[_write/_erase], rd32, wr32, crc32_run, ring_blank. */
#define FS_BASE 0xA3000u /* 64 KiB after the end of the updater's application */
#define FS_END  0xC8000u /* first byte of H1's ring: never claim it */
#define FS_ORIGINAL ((FS_END - FS_BASE) / 4096u)
#ifdef G1_DYNAMIC
#include "layout.h"
#define FS_LIMIT G1_COUNT(G1_MIN_SECTOR)
#define FS_N G1_COUNT(g1_first)
#define fs_sector(s) g1_sector(s)
#elif defined(G1_LIBRARY)
/* Keep the first 37 logical numbers (including pending GC victims) stable.
 * The loader owns E0..E4. The last page stays erased on every sector. */
#define FS_N (FS_ORIGINAL + 12u + 24u + 23u)
static unsigned fs_sector(unsigned s)
{
    if (s < FS_ORIGINAL) return 0xA3 + s;
    s -= FS_ORIGINAL;
    if (s < 12) return 0x97 + s;
    if (s < 36) return 0xC8 + s - 12;
    return 0xE5 + s - 36;
}
#else
#define FS_N FS_ORIGINAL
#define fs_sector(s) (FS_BASE / 4096u + (s))
#endif
#ifndef FS_LIMIT
#define FS_LIMIT FS_N
#endif
#define FS_PAY 232u
#define FS_CHUNK 1640u
#define FS_MAX 24576u
#include "fs_name.h"
#ifdef G1_EXTENTS
static int fs_pinned(FsName name);
#endif
#define FS_USER_KEYS 64u
#if G1_CATALOGUE
#define FS_KEYS 65u
#define FS_CAT_KEY 64u
#define FS_CAT_NAME UINT64_C(0xdc70001cf314043)
#define FS_VOLUME 0x32504647u
#else
#define FS_KEYS FS_USER_KEYS
#define FS_VOLUME 0x31504647u
#endif
#define FS_KEEP 28u
#define FS_WORK_PAGES 121u
#define FS_WORK 0u
#define FS_SETTINGS 33u
#define FS_SAMPLES 48u
#define FS_SECTOR 0x53463147u /* G1FS */
#define FS_PAGE 0x47503147u   /* G1PG */

#if defined(G1_SYSTEM) && !defined(G1_EXTENTS)
#include "g1fs_system.h"
#endif

enum { FS_DATA = 1, FS_ROOT, FS_DELETE, FS_RECLAIM };
enum { FS_OK, FS_BUSY, FS_SPACE, FS_BAD, FS_IO };
#ifdef G1_FREERTOS
/* No-ops during synchronous boot. Never switch inside a platform call. */
static void fs_checkpoint(void);
static void fs_erase_permission(void);
static void fs_timing(int erase, uint32_t elapsed);
#else
#define fs_checkpoint() ((void)0)
#define fs_erase_permission() ((void)0)
typedef struct { const uint8_t *p; uint32_t n; } FsSpan;
#endif
static struct {
    uint64_t high;
    FsName names[FS_KEYS];
    uint32_t wear[FS_LIMIT];
    uint16_t valid[FS_LIMIT], live[FS_LIMIT], root[FS_KEYS];
    uint8_t used[FS_LIMIT], ready[FS_LIMIT];
    unsigned cursor, blocked, reclaim;
    uint8_t page[256], publication[256], raw[FS_CHUNK], coded[8 * FS_PAY];
#ifndef G1_FREERTOS
    struct {
        FsSpan src[4];
        uint32_t key, size, offset, crc, bytes, sent, parts, changed, busy;
    } tx;
#endif
} fs;

static uint64_t fs_id(const uint8_t *p) { return rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static void fs_putid(uint8_t *p, uint64_t id) { wr32(p, (uint32_t)id); wr32(p + 4, (uint32_t)(id >> 32)); }
static unsigned fs_address(unsigned p) { return fs_sector(p / 16) * 4096u + (p % 16) * 256u; }
#if defined(G1_DYNAMIC) && defined(G1_SYSTEM)
/* Some SFC implementations retain the stock plaintext boundary. Probe the
 * actual mapping against raw NOR before mounting. Only Storage reads flash;
 * the two page slots cover pairwise comparisons. Long-lived roots below
 * have their own snapshots, never pointers into these rolling buffers. */
static struct {
    unsigned raw, next;
    uint8_t sector[4096], pair[2][256], read_root[256], write_root[256];
} fs_io;
static const uint8_t *fs_view(unsigned p, unsigned n)
{
    unsigned off = fs_address(p);
    const uint8_t *mapped = plat_data(off);
    if (!mapped || !fs_io.raw || off >= 0x93000u) return mapped;
    uint8_t *dst = n == 4096 ? fs_io.sector : fs_io.pair[fs_io.next++ & 1];
    if (st_read(off, dst, n)) { fs.blocked = 1; memset(dst, 0, n); }
    return dst;
}
static const uint8_t *fs_at(unsigned p) { return fs_view(p, 256); }
#define FS_SECTOR_AT(s) fs_view((s)*16, 4096)
#else
static const uint8_t *fs_at(unsigned p) { return plat_data(fs_address(p)); }
#define FS_SECTOR_AT(s) fs_at((s)*16)
#endif
static unsigned fs_capacity(void)
{
    unsigned n = FS_N;
    /* Quarantined first-use headers are unavailable to GC too. */
    for (unsigned s = 0; s < FS_N; s++)
        if (!fs.ready[s] && fs.used[s]) n--;
    return n;
}
/* The first 35 RAM positions cache application names. All other positions
 * are assigned on demand, never persisted. Keep assignments through GC so
 * a change in sector scan order cannot change a pending read's slot. */
static unsigned fs_lookup(FsName name)
{
    unsigned k;
#if G1_CATALOGUE
    if ((name & FS_NAME_MASK) == FS_CAT_NAME) return FS_CAT_KEY;
#endif
    for (k = 0; k < FS_USER_KEYS && fs.names[k]; ++k)
        if (!((fs.names[k] ^ name) & FS_NAME_MASK)) return k;
    return FS_KEYS;
}
static unsigned fs_slot(FsName name)
{
    char text[12];
    /* A journal page is movable and cannot provide a stable pointer. */
    if ((name & (FS_CONTIGUOUS | FS_RESERVED)) || !fs_name_text(name, text)) return FS_KEYS;
#ifdef G1_EXTENTS
    if (fs_pinned(name)) return FS_KEYS;
#endif
    unsigned k = fs_lookup(name);
    if (k == FS_KEYS) {
        for (k = 35; k < FS_USER_KEYS && fs.names[k]; ++k) {}
        if (k == FS_USER_KEYS) return FS_KEYS;
    }
    return k;
}
static FsName fs_entry(const uint8_t *p)
{
    uint32_t tag = rd32(p + 16);
    if (tag == 0xffff0000u) return fs_id(p + FS_NAME_AT);
#if G1_CATALOGUE
    return 0;
#else
    return (tag & 65535) ? 0 : fs_legacy_entry(tag >> 16);
#endif
}
static void fs_set_entry(uint8_t *p, FsName name)
{
    wr32(p + 16, 0xffff0000u);
    fs_putid(p + FS_NAME_AT, name);
}
static unsigned fs_compressed_name(FsName name)
{
    return !!(name & FS_COMPRESSED);
}
static unsigned fs_fail(void)
{
#ifndef G1_FREERTOS
    fs.tx.busy = 0;
#endif
    fs.blocked = 1;
    return FS_IO;
}
static uint32_t fs_crc(const uint8_t *p)
{
    static const uint8_t zero[4];
    uint32_t c = crc32_run(~FS_VOLUME, p, 20);
    return ~crc32_run(crc32_run(c, zero, 4), p + 24, 232);
}
static void fs_record(uint8_t *p, unsigned kind, unsigned key, uint64_t id, unsigned ord, unsigned len)
{
    memset(p, 255, 256);
    wr32(p, FS_PAGE);
    wr32(p + 4, kind | 0x100u | len << 16);
    fs_putid(p + 8, id);
    wr32(p + 16, ord | key << 16);
}
static int fs_program(unsigned page, uint8_t *p)
{
    if (fs.blocked || page >= FS_N * 16 || page % 16 == 15 || !ring_blank(fs_at(page), 256) || fs.blocked) return -1;
    wr32(p + 20, fs_crc(p));
#ifdef G1_FREERTOS
    uint32_t start = plat_ticks24();
#endif
    int rc = plat_data_write(fs_address(page), p, 256);
#ifdef G1_FREERTOS
    fs_timing(0, plat_ticks24() - start);
#endif
    if (rc || memcmp(fs_at(page), p, 256)) return -1;
    fs_checkpoint();
    return 0;
}
static void fs_header(unsigned s, uint64_t epoch, uint32_t wear)
{
    uint8_t *p = fs.page;
    memset(p, 255, 256);
    wr32(p, FS_SECTOR); wr32(p + 4, FS_VOLUME); fs_putid(p + 8, epoch);
    wr32(p + 16, wear); wr32(p + 24, fs_sector(s));
}
static int fs_open_sector(unsigned s, uint64_t epoch, uint32_t wear)
{
    fs_header(s, epoch, wear);
    if (fs_program(s * 16, fs.page)) return -1;
    fs.wear[s] = wear; fs.ready[s] = 1; fs.used[s] = 0;
    fs.valid[s] = fs.live[s] = 0;
    return 0;
}
static unsigned fs_free(void)
{
    unsigned s, n = 0;
    for (s = 0; s < FS_N; s++) n += 14 - fs.used[s];
    return n;
}
/* Prefer filling an opened sector. Once full, rotate among the least worn. */
static int fs_alloc(int avoid)
{
    unsigned j, best = FS_N;
    for (j = 0; j < FS_N; j++) {
        unsigned s = (fs.cursor + j) % FS_N;
        if ((int)s == avoid || fs.used[s] == 14) continue;
        if (fs.used[s]) return (int)s;
        if (best == FS_N || fs.wear[s] < fs.wear[best]) best = s;
    }
    return best == FS_N ? -1 : (int)best;
}
static unsigned fs_append(uint8_t *p, int avoid)
{
    int s = fs_alloc(avoid);
    unsigned pos;
    if (s < 0 || !fs.ready[s]) return 0;
    pos = s * 16 + ++fs.used[s];
    if (fs_program(pos, p)) return 0;
    fs.valid[s] |= 1u << (pos % 16);
    fs.cursor = (s + 1u) % FS_N;
    return pos;
}
/* Opening a sector overwrites fs.page. Prepare before constructing a record. */
static int fs_prepare_page(int avoid)
{
    int s = fs_alloc(avoid);
    return s < 0 || (!fs.ready[s] && fs_open_sector(s, ++fs.high, 0));
}

#if G1_CATALOGUE
#include "fs_lz.h"
_Static_assert(FS_CHUNK == 1640 && FS_CHUNK + (FS_CHUNK + 7)/8 <= sizeof fs.coded,
               "GFP2 literal bound");
#else
/* Fixed PackBits variant: high bit = repeat, low 7 bits = length minus
 * one. A run costs two bytes; only encode runs of at least three. */
static unsigned fs_pack(const uint8_t *x, unsigned n, uint8_t *out)
{
    unsigned i = 0, at = 0, lit = 0;
    while (i < n) {
        unsigned run = 1;
        while (run < 128 && i + run < n && x[i + run] == x[i]) run++;
        if (run >= 3) {
            out[at++] = (uint8_t)(127 + run); out[at++] = x[i];
            i += run; lit = 0;
        } else {
            if (!lit) out[at++] = 0;
            out[at - lit - 1] = (uint8_t)lit;
            out[at++] = x[i++];
            lit = (lit + 1) & 127u;
        }
    }
    return at;
}
static int fs_unpack(const uint8_t *x, unsigned n, uint8_t *out, unsigned want)
{
    unsigned i = 0, at = 0;
    while (i < n) {
        unsigned tag = x[i++], len = (tag & 127u) + 1;
        if (len > want - at) return -1;
        if (tag & 128u) {
            if (i == n) return -1;
            memset(out + at, x[i++], len);
        } else {
            if (len > n - i) return -1;
            memcpy(out + at, x + i, len); i += len;
        }
        at += len;
    }
    return at == want ? 0 : -1;
}
#endif

/* Resolve a logical fragment, accepting identical GC copies. Only boot,
 * maintenance and opening a file need a scan. Never called by the ISR. */
static int fs_find(const uint8_t *desc, uint16_t pos[8], int avoid)
{
    unsigned s, i, count = desc[10];
    if (!count || count > 8) return -1;
    memset(pos, 0, 16);
    for (s = 0; s < FS_N; s++) {
        if (s && !(s & 7u)) fs_checkpoint();
        if ((int)s == avoid) continue;
        for (i = 1; i <= fs.used[s]; i++) if (fs.valid[s] & (1u << i)) {
            const uint8_t *p = fs_at(16 * s + i);
            if (p[4] == FS_DATA && fs_id(p + 8) == fs_id(desc)) {
                unsigned a = rd32(p + 16) & 65535u;
                if (a >= count || (pos[a] && memcmp(fs_at(pos[a]), p, 256))) return -1;
                pos[a] = (uint16_t)(16 * s + i);
            }
        }
    }
    for (i = 0; i < count; i++) if (!pos[i]) return -1;
    fs_checkpoint(); /* finish the last partial group before decoding */
    return 0;
}
static int fs_gather(const uint16_t pos[8], unsigned count, int mark)
{
    unsigned i, n = 0;
    for (i = 0; i < count; i++) {
        const uint8_t *p = fs_at(pos[i]);
        unsigned len = rd32(p + 4) >> 16;
        if (!len || len > FS_PAY || (i + 1 < count && len != FS_PAY)) return -1;
        if (mark) fs.live[pos[i] / 16] |= 1u << (pos[i] % 16);
        memcpy(fs.coded + n, p + 24, len); n += len;
    }
    return (int)n;
}
static int fs_decode(unsigned key, const uint8_t *d, unsigned len, int mark, int avoid)
{
    unsigned n = rd32(d + 7) >> 8 & 65535u;
    uint16_t pos[8];
    int bytes;
    if (!n || n > FS_CHUNK || n > FS_MAX - len || fs_find(d, pos, avoid)) return -1;
    bytes = fs_gather(pos, d[10], mark);
    if (bytes < 0) return -1;
    if (fs_compressed_name(fs.names[key])) {
        if (fs_unpack(fs.coded, (unsigned)bytes, fs.raw, n)) return -1;
    } else {
        if ((unsigned)bytes != n) return -1;
        memcpy(fs.raw, fs.coded, n);
    }
    return (int)n;
}
typedef int (*FsSink)(unsigned, const uint8_t *, unsigned);
static int fs_read(unsigned key, FsSink sink, int mark, int avoid)
{
    unsigned i, len = 0;
    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t *r;
    if (key >= FS_KEYS || !fs.root[key]) return -1;
    r = fs_at(fs.root[key]);
#if defined(G1_DYNAMIC) && defined(G1_SYSTEM)
    if (fs_io.raw) { memcpy(fs_io.read_root, r, 256); r = fs_io.read_root; }
#endif
    if (mark) fs.live[fs.root[key] / 16] |= 1u << (fs.root[key] % 16);
    if (r[4] == FS_DELETE) return sink ? -1 : 0;
    if (r[32] > 15 || (rd32(r + 4) >> 16) != 64u + 11u * r[32]) return -1;
#if G1_CATALOGUE
    if (key == FS_CAT_KEY) {
        if (r[32] != 13) return -1;
        for (const uint8_t *d = r + 88; d < r + 88 + 13*11; d += 11) {
            if (d[8] != 221 || d[9] || d[10] != 1) return -1;
            for (const uint8_t *a = r + 88; a < d; a += 11)
                if (fs_id(a) == fs_id(d)) return -1;
        }
    }
#endif
    for (i = 0; i < r[32]; i++) {
        int n = fs_decode(key, r + 88 + 11 * i, len, mark, avoid);
        if (n < 0) return -1;
        crc = crc32_run(crc, fs.raw, n);
        if (sink && sink(len, fs.raw, n)) return -1;
        len += n;
        fs_checkpoint(); /* one gather/decode/CRC */
    }
    return len == rd32(r + 24) && ~crc == rd32(r + 28) ? 0 : -1;
}
static inline int fs_read_name(FsName name, FsSink sink)
{
    return fs_read(fs_lookup(name), sink, 0, -1);
}
static int fs_mark(int avoid)
{
    unsigned k;
    memset(fs.live, 0, sizeof fs.live);
    for (k = 0; k < FS_KEYS; k++) if (fs.root[k] && fs_read(k, 0, 1, avoid)) return -1;
    return 0;
}

/* Find newest publications, allowing a copied root outside the victim. */
static int fs_index(int avoid)
{
    unsigned s, i;
    memset(fs.root, 0, sizeof fs.root);
    for (s = 0; s < FS_N; s++) if ((int)s != avoid) {
        if (!(s & 7u)) fs_checkpoint();
        for (i = 1; i <= fs.used[s]; i++) if (fs.valid[s] & (1u << i)) {
            unsigned page = s * 16 + i;
            const uint8_t *p = fs_at(page);
            if (p[4] == FS_ROOT || p[4] == FS_DELETE) {
                FsName name = fs_entry(p);
                unsigned k = fs_slot(name);
                const uint8_t *old;
                if (k >= FS_KEYS) return -1;
#if G1_CATALOGUE
                if (k == FS_CAT_KEY && (name != FS_CAT_NAME || p[4] != FS_ROOT)) return -1;
#endif
                old = fs.root[k] ? fs_at(fs.root[k]) : 0;
                if (old && fs_id(p + 8) == fs_id(old + 8) && memcmp(p, old, 256)) return -1;
                if (!old || fs_id(p + 8) > fs_id(old + 8)) {
                    fs.names[k] = name;
                    fs.root[k] = (uint16_t)page;
                }
            }
        }
    }
    return fs_mark(avoid);
}
static int fs_mount(void)
{
    unsigned s, i, bad = FS_N;
    memset(&fs, 0, sizeof fs);
    for (i = 0; i < 35; ++i) fs.names[i] = fs_legacy_entry(i);
#if G1_CATALOGUE
    fs.names[FS_CAT_KEY] = FS_CAT_NAME;
#endif
#ifdef G1_DYNAMIC
    if (g1_first < G1_MIN_SECTOR || g1_first > G1_MAX_SECTOR) return fs_fail();
#ifdef G1_SYSTEM
    const uint8_t *mapped = plat_data(fs_address(0));
    if (!mapped || st_read(fs_address(0), fs_io.sector, 256)) return fs_fail();
    fs_io.raw = memcmp(mapped, fs_io.sector, 256) != 0;
#endif
#endif
    for (s = 0; s < FS_N; s++) {
        const uint8_t *h = FS_SECTOR_AT(s);
#if defined(G1_LIBRARY) && !defined(G1_DYNAMIC) && !G1_CATALOGUE
        /* Existing legacy, panel and radio records are never free space.
         * A torn erase may only resume via an already committed GC record. */
        if (s >= FS_ORIGINAL && h && !ring_blank(h, 4096) &&
            (rd32(h) != FS_SECTOR || rd32(h + 4) != FS_VOLUME)) {
            fs.used[s] = 14;
            continue;
        }
#endif
        if (!h || !ring_blank(h + 3840, 256)) return fs_fail();
        if (ring_blank(h, 4096)) continue; /* lazy sector initialisation */
#if G1_CATALOGUE
        /* Even a pending erase must not consume a foreign volume. */
        if (rd32(h) == FS_SECTOR && rd32(h + 4) == 0x31504647u) return fs_fail();
#endif
        if (rd32(h) != FS_SECTOR || rd32(h + 4) != FS_VOLUME || rd32(h + 24) != fs_sector(s) ||
            rd32(h + 20) != fs_crc(h)) {
            /* Several first-use opens can be interrupted on successive
             * boots. Only quarantine an exact nonempty prefix with no
             * records. A reclaim victim is resolved separately below. */
            fs_header(s, fs_id(h + 8), 0);
            wr32(fs.page + 20, fs_crc(fs.page));
            for (i = 0; i < 28 && h[i] == fs.page[i]; i++) {}
            if (i && ring_blank(h + i, 4096 - i)) {
                fs.used[s] = 14;
                continue;
            }
            if (bad != FS_N) return fs_fail();
            bad = s;
            continue;
        }
        fs.ready[s] = 1; fs.wear[s] = rd32(h + 16);
        if (fs_id(h + 8) > fs.high) fs.high = fs_id(h + 8);
        for (i = 1; i <= 14; i++) {
            unsigned page = s * 16 + i;
            const uint8_t *p = fs_at(page);
            if (ring_blank(p, 256)) continue;
            fs.used[s] = (uint8_t)i;
            uint32_t mismatch = rd32(p + 20) ^ fs_crc(p);
#if G1_CATALOGUE
            /* CRC32 seed difference propagated through 256 bytes. A valid
             * GFP1 page is a profile mix, not a torn append. */
            if (mismatch == 0xa6b85d6fu) return fs_fail();
#endif
            if (mismatch) continue; /* torn append */
            if (rd32(p) != FS_PAGE || p[5] != 1 || p[4] < FS_DATA || p[4] > FS_RECLAIM ||
                !fs_id(p + 8) || (rd32(p + 4) >> 16) > FS_PAY) return fs_fail();
            fs.valid[s] |= 1u << i;
            if (fs_id(p + 8) > fs.high) { fs.high = fs_id(p + 8); fs.cursor = (s + 1) % FS_N; }
            if (p[4] == FS_RECLAIM && (!fs.reclaim || fs_id(p + 8) > fs_id(fs_at(fs.reclaim) + 8)))
                fs.reclaim = page;
        }
    }
    if (fs.high > ~(uint64_t)0 - 4096) return fs_fail();
    if (fs.reclaim) {
        const uint8_t *r = fs_at(fs.reclaim);
        s = rd32(r + 24);
        if (s >= FS_N || s == fs.reclaim / 16 || (rd32(r + 4) >> 16) != 16) return fs_fail();
        uint64_t victim_epoch = fs.ready[s] ? fs_id(fs_at(s * 16) + 8) : 0;
        if (fs.ready[s] && victim_epoch >= fs_id(r + 8)) fs.reclaim = 0;
        else {
            if (bad != FS_N && bad != s) return fs_fail();
            if (fs.ready[s] && victim_epoch != fs_id(r + 32)) return fs_fail();
            bad = FS_N; fs.valid[s] = 0; fs.used[s] = 14; /* never read a half-erased victim */
        }
    }
    if (bad != FS_N) return fs_fail();
    if (fs_index(-1) || fs.blocked) return fs_fail();
    return FS_OK;
}
static unsigned fs_bits(unsigned mask)
{
    unsigned n = 0;
    while (mask) { mask &= mask - 1; n++; }
    return n;
}
/* One verified intent outside the victim makes the erase restartable.
 * Only call in silence. The last, possibly interrupted, attempt counts once. */
static int fs_finish_gc(void)
{
    const uint8_t *r = fs_at(fs.reclaim);
    unsigned v = rd32(r + 24);
    if (!ring_blank(FS_SECTOR_AT(v), 4096)) {
        if (fs.blocked) return fs_fail();
        fs_erase_permission();
#ifdef G1_FREERTOS
        uint32_t start = plat_ticks24();
#endif
        int rc = plat_data_erase(fs_sector(v) * 4096);
#ifdef G1_FREERTOS
        fs_timing(1, plat_ticks24() - start);
#endif
        if (rc) return fs_fail();
        fs_checkpoint();
    }
    if (!ring_blank(FS_SECTOR_AT(v), 4096) || fs_open_sector(v, fs_id(r + 8), rd32(r + 28))) return fs_fail();
    fs.reclaim = 0;
    return FS_OK;
}
static int fs_gc(void)
{
    unsigned s, j, v = FS_N, score = 9999, lo = FS_N, hi = 0, sum = 0;
    uint16_t old[FS_KEYS];
    uint8_t *p = fs.page;
#ifndef G1_FREERTOS
    if (fs.tx.busy) return FS_BAD;
#endif
    if (fs.blocked) return FS_BAD;
    if (fs.reclaim) return fs_finish_gc();
    if (fs_mark(-1)) return fs_fail();
    for (s = 0; s < FS_N; s++) {
        if (!fs.ready[s]) continue;
        if (fs.used[s] && (lo == FS_N || fs.wear[s] < fs.wear[lo])) lo = s;
        if (hi < fs.wear[s]) hi = fs.wear[s];
        sum += fs.wear[s];
    }
    if (lo == FS_N) return FS_SPACE;
    for (j = 0; j < FS_N; j++) {
        unsigned cost, live, penalty;
        s = (fs.cursor + j) % FS_N;
        if (!fs.ready[s] || !fs.used[s]) continue;
        live = fs_bits(fs.live[s]);
        if (live + 1 >= fs.used[s]) continue;
        penalty = (fs.wear[s] - fs.wear[lo]) / 4;
        cost = live + (penalty > 28 ? 28 : penalty) + 14 - fs.used[s];
        if (cost < score) { score = cost; v = s; }
    }
    if (hi - fs.wear[lo] > 32 && !(sum & 15) && fs_free() > FS_KEEP + 14) v = lo;
    if (v == FS_N || fs_free() < 15) return FS_SPACE;
    /* Open only destinations actually used. Never allocate in the victim. */
    for (j = 1; j <= 14; j++) if (fs.live[v] & (1u << j)) {
        if (fs_prepare_page((int)v)) return fs_fail();
        memcpy(p, fs_at(v * 16 + j), 256);
        if (!fs_append(p, (int)v)) return fs_fail();
    }
    memcpy(old, fs.root, sizeof old);
    if (fs_index((int)v)) return fs_fail();
    for (j = 0; j < FS_KEYS; j++) if (old[j] && (!fs.root[j] || memcmp(fs_at(old[j]), fs_at(fs.root[j]), 256)))
        return fs_fail();
    if (fs.wear[v] == 0xFFFFFFFFu || fs_prepare_page((int)v)) return fs_fail();
    fs_record(p, FS_RECLAIM, 65535, ++fs.high, 0, 16);
    wr32(p + 24, v); wr32(p + 28, fs.wear[v] + 1); fs_putid(p + 32, fs_id(fs_at(v * 16) + 8));
    fs.reclaim = fs_append(p, (int)v);
    if (!fs.reclaim) return fs_fail();
    return fs_finish_gc();
}

static int fs_admit(unsigned key, unsigned n)
{
    unsigned i, need, live = 0;
    if (fs.blocked || key >= FS_USER_KEYS || n > FS_MAX || fs.reclaim) return FS_BAD;
    need = ((n + FS_CHUNK - 1) / FS_CHUNK) * 8 + 1;
    if (key != FS_WORK) {
        if (fs_mark(-1)) return fs_fail();
        for (i = 0; i < FS_N; i++) live += fs_bits(fs.live[i]);
        if (live + need + FS_WORK_PAGES > 10 * fs_capacity()) return FS_SPACE;
    }
    if (fs_free() < need + FS_KEEP + (key == FS_WORK ? 0 : FS_WORK_PAGES)) return FS_SPACE;
    return FS_OK;
}
#ifndef G1_FREERTOS
/* Bare foreground returns after each page; the caller owns the spans. */
static int fs_begin_name(FsName name, const FsSpan src[4])
{
    unsigned key = fs_slot(name);
    unsigned i, n = 0;
    int status;
    if (fs.tx.busy) return FS_BAD;
    for (i = 0; i < 4; i++) {
        if (src[i].n > FS_MAX - n || (src[i].n && !src[i].p)) return FS_BAD;
        n += src[i].n;
    }
    status = fs_admit(key, n);
    if (status != FS_OK) return status;
    memset(&fs.tx, 0, sizeof fs.tx);
    memcpy(fs.tx.src, src, sizeof fs.tx.src);
    fs.tx.size = n; fs.tx.key = key; fs.tx.busy = 1; fs.tx.crc = 0xFFFFFFFFu;
    fs_record(fs.publication, FS_ROOT, key, 0, 0, 64);
    fs_set_entry(fs.publication, name);
    return FS_OK;
}
static int fs_begin(unsigned key, const FsSpan src[4])
{
    return fs_begin_name(key < 35 ? fs.names[key] : fs_legacy_entry(key), src);
}
static void fs_fill(unsigned offset, unsigned n)
{
    unsigned i, at = 0;
    for (i = 0; i < 4 && n; i++) {
        FsSpan *a = &fs.tx.src[i];
        unsigned take;
        if (offset >= a->n) { offset -= a->n; continue; }
        take = a->n - offset;
        if (take > n) take = n;
        memcpy(fs.raw + at, a->p + offset, take);
        at += take; n -= take; offset = 0;
    }
}
#endif
static int fs_same(const uint8_t *old, const uint8_t *d, unsigned bytes)
{
    unsigned i, at = 0;
    uint16_t pos[8];
    if (memcmp(old + 8, d + 8, 3) || fs_find(old, pos, -1)) return 0;
    for (i = 0; i < d[10]; i++) {
        const uint8_t *p = fs_at(pos[i]);
        unsigned n = rd32(p + 4) >> 16;
        if (n > bytes - at || memcmp(p + 24, fs.coded + at, n)) return 0;
        at += n;
    }
    return at == bytes;
}
static unsigned fs_encode(FsName name, const uint8_t *src, unsigned n, uint8_t *d)
{
    unsigned bytes = n;
    if (fs_compressed_name(name)) bytes = fs_pack(src, n, fs.coded);
    else memcpy(fs.coded, src, n);
    d[8] = (uint8_t)n; d[9] = (uint8_t)(n >> 8); d[10] = (uint8_t)((bytes + FS_PAY - 1) / FS_PAY);
    return bytes;
}
static int fs_commit(unsigned key, unsigned size, unsigned crc, unsigned parts)
{
    uint8_t *r = fs.publication;
    unsigned pos;
    fs_putid(r + 8, ++fs.high);
    r[6] = (uint8_t)(64 + 11 * parts);
    wr32(r + 24, size); wr32(r + 28, ~crc); r[32] = (uint8_t)parts;
    pos = fs_append(r, -1);
    if (!pos) return fs_fail();
    fs.root[key] = (uint16_t)pos;
    fs.names[key] = fs_entry(r);
    return FS_OK;
}
#ifdef G1_FREERTOS
/* Only on a failed worst-case admission: measure the immutable work image
 * before spending any pages. A small edit or truncation can fit even when
 * no sector is reclaimable. Never borrow the collector's reserve. */
static int fs_work_fits(FsName name, const uint8_t *old, const uint8_t *src, unsigned size)
{
    unsigned pages = 0, parts = 0, free = fs_free();
    while (size) {
        uint8_t d[11];
        unsigned n = size > FS_CHUNK ? FS_CHUNK : size;
        unsigned bytes = fs_encode(name, src, n, d);
        fs_checkpoint();
        if (!old || parts >= old[32] || !fs_same(old + 88 + 11 * parts, d, bytes)) {
            pages += d[10];
            if (pages + 1 + FS_KEEP > free) return 0;
        }
        parts++;
        src += n;
        size -= n;
    }
    return free > FS_KEEP || (!pages && old && old[32] == parts && fs.names[FS_WORK] == name);
}

/* The task stack is the continuation. Only the immutable request and codec
 * buffers survive a switch; there is no externally visible transaction. */
static int fs_write_name(FsName name, const uint8_t *src, unsigned size)
{
    unsigned key = fs_slot(name);
    unsigned at = 0, parts = 0, changed = 0;
    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t *old;
    int status = fs_admit(key, size);
    if (status != FS_OK && !(status == FS_SPACE && key == FS_WORK)) return status;
    if (size && !src) return FS_BAD;
    old = fs.root[key] ? fs_at(fs.root[key]) : 0;
#if defined(G1_DYNAMIC) && defined(G1_SYSTEM)
    if (old && fs_io.raw) { memcpy(fs_io.write_root, old, 256); old = fs_io.write_root; }
#endif
    if (old && old[4] != FS_ROOT) old = 0;
    if (status == FS_SPACE && !fs_work_fits(name, old, src, size)) return FS_SPACE;
    fs_record(fs.publication, FS_ROOT, key, 0, 0, 64);
    fs_set_entry(fs.publication, name);
    while (at < size) {
        uint8_t *d = fs.publication + 88 + 11 * parts;
        unsigned n = size - at, bytes;
        if (n > FS_CHUNK) n = FS_CHUNK;
        crc = crc32_run(crc, src + at, n);
        bytes = fs_encode(name, src + at, n, d);
        fs_checkpoint();
        if (old && parts < old[32] && fs_same(old + 88 + 11 * parts, d, bytes)) {
            memcpy(d, old + 88 + 11 * parts, 11);
        } else {
            changed = 1;
            fs_putid(d, ++fs.high);
            for (unsigned sent = 0; sent < bytes; sent += FS_PAY) {
                unsigned len = bytes - sent;
                if (len > FS_PAY) len = FS_PAY;
                if (fs_prepare_page(-1)) return fs_fail();
                fs_record(fs.page, FS_DATA, 65535, fs_id(d), sent / FS_PAY, len);
                memcpy(fs.page + 24, fs.coded + sent, len);
                if (!fs_append(fs.page, -1)) return fs_fail();
            }
        }
        at += n;
        parts++;
    }
    if (!changed && old && old[32] == parts && fs.names[key] == name) return FS_OK;
    if (fs_prepare_page(-1)) return fs_fail();
    return fs_commit(key, size, crc, parts);
}
static int fs_write(unsigned key, const uint8_t *src, unsigned size)
{
    return fs_write_name(key < 35 ? fs.names[key] : fs_legacy_entry(key), src, size);
}
#else
/* At most one page program per call, including opening a fresh sector. */
static int fs_step(void)
{
    unsigned key = fs.tx.key, n;
    uint8_t *r = fs.publication, *d = r + 88 + 11 * fs.tx.parts;
    const uint8_t *old = fs.root[key] ? fs_at(fs.root[key]) : 0;
#if defined(G1_DYNAMIC) && defined(G1_SYSTEM)
    if (old && fs_io.raw) { memcpy(fs_io.write_root, old, 256); old = fs_io.write_root; }
#endif
    int s;
    if (!fs.tx.busy || fs.blocked) return FS_BAD;
    if (!fs.tx.bytes && fs.tx.offset < fs.tx.size) {
        n = fs.tx.size - fs.tx.offset;
        if (n > FS_CHUNK) n = FS_CHUNK;
        fs_fill(fs.tx.offset, n);
        fs.tx.crc = crc32_run(fs.tx.crc, fs.raw, n);
        fs.tx.bytes = fs_encode(fs_entry(r), fs.raw, n, d);
        fs.tx.offset += n;
        if (old && old[4] == FS_ROOT && fs.tx.parts < old[32] &&
            fs_same(old + 88 + 11 * fs.tx.parts, d, fs.tx.bytes)) {
            memcpy(d, old + 88 + 11 * fs.tx.parts, 11);
            fs.tx.parts++; fs.tx.bytes = 0;
            return FS_BUSY;
        }
        fs.tx.changed = 1;
        fs_putid(d, ++fs.high);
    }
    if (!fs.tx.bytes && !fs.tx.changed && old && old[4] == FS_ROOT && old[32] == fs.tx.parts &&
        fs.names[key] == fs_entry(r)) {
        fs.tx.busy = 0;
        return FS_OK;
    }
    s = fs_alloc(-1);
    if (s < 0) return fs_fail();
    if (!fs.ready[s]) {
        if (fs_open_sector((unsigned)s, ++fs.high, 0)) return fs_fail();
        return FS_BUSY;
    }
    if (fs.tx.bytes) {
        n = fs.tx.bytes - fs.tx.sent;
        if (n > FS_PAY) n = FS_PAY;
        fs_record(fs.page, FS_DATA, 65535, fs_id(d), fs.tx.sent / FS_PAY, n);
        memcpy(fs.page + 24, fs.coded + fs.tx.sent, n);
        if (!fs_append(fs.page, -1)) return fs_fail();
        fs.tx.sent += n;
        if (fs.tx.sent == fs.tx.bytes) {
            fs.tx.sent = fs.tx.bytes = 0; fs.tx.parts++;
        }
        return FS_BUSY;
    }
    fs.tx.busy = 0;
    return fs_commit(key, fs.tx.size, fs.tx.crc, fs.tx.parts);
}
#endif

/* Project keys 1..32 and work share a representation. Clone only the root;
 * retain tombstones (bounded by the key count) so old copies never return. */
static int fs_publish_name(FsName name, int src)
{
    unsigned dst = fs_slot(name);
    unsigned n = 0, k, pos;
#ifndef G1_FREERTOS
    if (fs.tx.busy) return FS_BAD;
#endif
    if (fs.blocked || fs.reclaim || dst >= FS_USER_KEYS || src >= (int)FS_USER_KEYS || (src < 0 && !dst)) return FS_BAD;
    if (src >= 0 && fs_compressed_name(name) != fs_compressed_name(fs.names[src])) return FS_BAD;
    if (src >= 0 && (!fs.root[src] || fs_at(fs.root[src])[4] != FS_ROOT)) return FS_BAD;
    /* A tombstone can release live data when GC alone cannot make space. */
    if (fs_free() <= FS_KEEP + (src < 0 ? 0 : FS_WORK_PAGES)) return FS_SPACE;
    if (fs_mark(-1)) return fs_fail();
    for (k = 0; k < FS_N; k++) n += fs_bits(fs.live[k]);
    if (src >= 0 && dst && n + FS_WORK_PAGES + 1 > fs_capacity() * 10) return FS_SPACE;
    if (fs_prepare_page(-1)) return fs_fail();
    if (src < 0) fs_record(fs.page, FS_DELETE, dst, ++fs.high, 0, 0);
    else {
        memcpy(fs.page, fs_at(fs.root[src]), 256);
        fs_putid(fs.page + 8, ++fs.high);
    }
    fs_set_entry(fs.page, name);
    pos = fs_append(fs.page, -1);
    if (!pos) return fs_fail();
    fs.root[dst] = (uint16_t)pos;
    fs.names[dst] = name;
    return FS_OK;
}
static int fs_publish(unsigned dst, int src)
{
    if (dst > 32 || src > 32) return FS_BAD;
    FsName name = fs.names[dst];
    if (src >= 0) name = (name & ~FS_COMPRESSED) | (fs.names[src] & FS_COMPRESSED);
    return fs_publish_name(name, src);
}
