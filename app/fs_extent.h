/* Mount under the storage owner, after seeding the application names.
 * The directory and payloads stay mapped through journal remounts. */
#define FS_DRAWERS 21u
#define FS_PARENT_AT (8u * FS_DRAWERS)
#define FS_CLASS_AT (FS_PARENT_AT + FS_DRAWERS)
#define FS_FILE_AT (FS_CLASS_AT + 3u)
typedef struct {
    const uint8_t *base;
    uint32_t count;
    const uint8_t *drawers;
} FsExtents;

/* The same immutable directory remains registered during journal remounts
 * and GC. Change mappings only during an exclusive whole-image restart. */
static FsExtents fs_pins;

static inline FsName fs_drawer_name(unsigned i)
{
    return fs_pins.drawers ? fs_id(fs_pins.drawers + 8*i) : 0;
}

/* Directory indices are local to the immutable volume. Journal classes
 * depend only on stable application roles, never the order of GC replay. */
static inline unsigned fs_parent(unsigned k)
{
    if (!fs_pins.drawers) return 0;
    if (k < FS_KEYS)
        return fs_pins.drawers[FS_CLASS_AT + (k <= 32 ? 0 : k <= 34 ? 1 : 2)];
    if (k < FS_KEYS + 64) return fs_pins.drawers[FS_FILE_AT + k - FS_KEYS];
    return fs_pins.drawers[FS_PARENT_AT + k - FS_KEYS - 64];
}

typedef struct {
    FsName name;
    const uint8_t *stored, *logical;
    uint32_t bytes, size, crc;
} FsExtent;

static const uint8_t *fs_extent_entry(const FsExtents *v, uint32_t i)
{
    return v->base + 20 + 24 * i;
}

/* Bound mount scratch independently of the size of an asset. Feed one
 * complete PackBits token at a time through the journal decoder. */
static int fs_extent_verify(const uint8_t *p, uint32_t bytes, uint32_t size, uint32_t crc)
{
    uint8_t buf[128];
    uint32_t c = 0xffffffffu;
    while (bytes) {
        unsigned n = (*p & 127u) + 1;
        unsigned take = (*p & 128u) ? 2 : 1 + n;
        if (take > bytes || n > size || fs_unpack(p, take, buf, n)) return -1;
        c = crc32_run(c, buf, n);
        size -= n;
        bytes -= take;
        p += take;
    }
    return size || ~c != crc ? -1 : 0;
}

/* On failure leave the caller's previous mount untouched. */
static int fs_extent_mount(FsExtents *out, const uint8_t *base, uint32_t total)
{
    if (!out || !base || ((uintptr_t)base & 3) || total < 20 || (total & 3) ||
        fs.blocked || !fs.names[0] || memcmp(base, "G1FSGFX1", 8) ||
        rd32(base + 12) != total) return -1;
    FsExtents v = {base, rd32(base + 8), 0};
    if (!v.count || v.count > 64 || v.count > (total - 20) / 24) return -1;
    uint32_t c = crc32_run(0xffffffffu, base, 16);
    if (~crc32_run(c, base + 20, total - 20) != rd32(base + 16)) return -1;

    FsName prev = 0;
    uint32_t at = 20 + 24 * v.count;
    for (uint32_t i = 0; i < v.count; ++i) {
        const uint8_t *e = fs_extent_entry(&v, i);
        FsName name = fs_id(e), id = name & FS_NAME_MASK;
        char text[12];
        if (!(name & FS_CONTIGUOUS) || (name & FS_RESERVED) || !fs_name_text(name, text) ||
            id <= prev || fs_lookup(id) != FS_KEYS) return -1;
        /* fs_mount preassigns 0..34. Reserve the remaining legacy names
         * too, even when no corresponding journal record exists yet. */
        for (unsigned k = 35; k < FS_KEYS; ++k)
            if (id == fs_default_name(k)) return -1;
        prev = id;
        uint32_t bytes = rd32(e + 12), size = rd32(e + 16), crc = rd32(e + 20);
        if (rd32(e + 8) != at || !bytes || !size || bytes > total - at) return -1;
        if (name & FS_COMPRESSED) {
            if (fs_extent_verify(base + at, bytes, size, crc)) return -1;
        } else if (bytes != size || crc32_of(base + at, size) != crc) return -1;
        at += bytes;
        /* total is aligned, so advancing to the next boundary cannot wrap. */
        while (at & 3) if (base[at++]) return -1;
    }
    unsigned n = FS_FILE_AT + v.count;
    if (total - at != 4 + ((n + 3) & ~3u) || memcmp(base + at, "DRW1", 4)) return -1;
    const uint8_t *d = v.drawers = base + at + 4;
    for (unsigned i = 0; i < FS_DRAWERS; i++) {
        FsName name = fs_id(d + i*8);
        char text[12];
        /* Extensionless names cannot alias any legacy application slot. */
        if (name >> 48 || !fs_name_text(name, text) || fs_lookup(name) != FS_KEYS ||
            d[FS_PARENT_AT+i] != (i < 4 ? 0 : 4)) return -1;
        for (unsigned j = 0; j < i; j++) if (fs_id(d + j*8) == name) return -1;
        for (unsigned j = 0; j < v.count; j++)
            if ((fs_id(fs_extent_entry(&v, j)) & FS_NAME_MASK) == name) return -1;
    }
    for (unsigned i = FS_CLASS_AT; i < n; i++)
        if (!d[i] || d[i] > FS_DRAWERS) return -1;
    while (n & 3) if (d[n++]) return -1;
    *out = v;
    fs_pins = v;
    return 0;
}

static int fs_extent_lookup(const FsExtents *v, FsName name, FsExtent *out)
{
    uint32_t lo = 0, hi = v->count;
    name &= FS_NAME_MASK;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const uint8_t *e = fs_extent_entry(v, mid);
        FsName word = fs_id(e), id = word & FS_NAME_MASK;
        if (id < name) lo = mid + 1;
        else if (id > name) hi = mid;
        else {
            if (!out) return 0;
            const uint8_t *p = v->base + rd32(e + 8);
            *out = (FsExtent){word, p, (word & FS_COMPRESSED) ? 0 : p,
                              rd32(e + 12), rd32(e + 16), rd32(e + 20)};
            return 0;
        }
    }
    return -1;
}

static int fs_pinned(FsName name)
{
    for (unsigned i = 0; i < FS_DRAWERS; ++i)
        if (fs_drawer_name(i) == (name & FS_NAME_MASK)) return 1;
    return !fs_extent_lookup(&fs_pins, name, 0);
}

/* Copy a looked-up view into independent RAM. Discard dst on error.
 * FS_RAM_EXEC is metadata only; success grants no execution authority. */
static int fs_extent_copy(const FsExtent *f, uint8_t *dst, uint32_t capacity)
{
    if (!dst || f->size > capacity) return -1;
    if (f->logical) memcpy(dst, f->logical, f->size);
    else if (fs_unpack(f->stored, f->bytes, dst, f->size)) return -1;
    return crc32_of(dst, f->size) == f->crc ? 0 : -1;
}
