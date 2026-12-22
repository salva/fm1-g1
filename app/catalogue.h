/* Boot-only projection of CAT2. Files are indexed by their stable backing
 * slots, drawers by physical row, including holes. No NOR pointers survive. */
enum { CAT_FILES = 128, CAT_OBJECTS = CAT_FILES + FS_DRAWERS };
static struct {
    FsName name[CAT_OBJECTS];
    uint8_t parent[CAT_OBJECTS];
} fs_cat;

static inline unsigned fs_parent(unsigned k) { return fs_cat.parent[k]; }
static inline FsName fs_drawer_name(unsigned i) { return fs_cat.name[CAT_FILES + i]; }

static unsigned fs_visible_key(FsName name, unsigned first, unsigned end)
{
    FsName id = name & FS_NAME_MASK;
    if (id)
        for (unsigned k = first; k < end; ++k)
            if ((fs_cat.name[k] & FS_NAME_MASK) == id) return k;
    return end;
}

static int fs_cat_leaf(unsigned at, const uint8_t *p, unsigned n)
{
    if (n != 221) return -1;
    for (unsigned i = 0; i < 13; ++i, p += 17) {
        unsigned row = at / 17 + i, parent = p[8];
        FsName name = fs_id(p), ref = fs_id(p + 9), backing;
        if (!name) {
            if (parent || ref) return -1;
            continue;
        }
        char text[12];
        if (parent > FS_DRAWERS || !fs_name_text(name, text) ||
            (name & FS_NAME_MASK) == FS_CAT_NAME ||
            fs_visible_key(name, 0, CAT_OBJECTS) != CAT_OBJECTS) return -1;
        unsigned k;
        if (row < FS_DRAWERS) {
            if (ref || name >> 48) return -1;
            k = CAT_FILES + row;
        } else {
            if (ref & FS_RESERVED) {
                uint64_t index = ref - FS_RESERVED - 1;
                if (index >= fs_pins.count) return -1;
                k = FS_CAT_KEY + index;
                backing = fs_id(fs_extent_entry(&fs_pins, index));
            } else {
                if (ref - 1 > FS_NAME_MASK || ref - 1 == FS_CAT_NAME) return -1;
                k = fs_lookup(ref - 1);
                if (k >= FS_CAT_KEY) return -1;
                backing = fs.names[k];
                if (k < 35 && backing != fs_legacy_entry(k)) return -1;
            }
            if (fs_cat.name[k] || ((name ^ backing) & ~FS_NAME_MASK)) return -1;
        }
        fs_cat.name[k] = name;
        fs_cat.parent[k] = parent;
    }
    return 0;
}

/* GFP2 verifies the internal ROOT's thirteen distinct single-page fragments
 * and logical CRC. Project each leaf directly without caching its references. */
static int fs_cat_validate(void)
{
    if (!fs_pins.count || fs.names[FS_CAT_KEY] != FS_CAT_NAME) return -1;
    if (fs_read(FS_CAT_KEY, fs_cat_leaf, 0, -1)) return -1;
    for (unsigned k = 0; k < FS_CAT_KEY; ++k) {
        const uint8_t *r = fs.root[k] ? fs_at(fs.root[k]) : 0;
        int live = r && r[4] == FS_ROOT;
        if (live && !rd32(r + 24)) return -1;
        if (k == FS_WORK && !live) return -1;
        if (!!fs_cat.name[k] != (k < 35 || live)) return -1;
    }
    for (unsigned i = 0; i < fs_pins.count; ++i)
        if (!fs_cat.name[FS_CAT_KEY + i]) return -1;
    for (unsigned k = 0; k < CAT_OBJECTS; ++k) {
        unsigned parent = fs_parent(k);
        for (unsigned depth = 0; parent; ++depth) {
            if (depth >= FS_DRAWERS || !fs_drawer_name(parent - 1)) return -1;
            parent = fs_parent(CAT_FILES + parent - 1);
        }
    }
    return fs.blocked ? -1 : 0;
}

static int fs_catalogue_mount(void)
{
    memset(&fs_cat, 0, sizeof fs_cat);
    if (!fs_cat_validate()) return 0;
    memset(&fs_cat, 0, sizeof fs_cat);
    return -1;
}

static int fs_read_visible(FsName name, FsSink sink)
{
    unsigned k = fs_visible_key(name, 0, FS_CAT_KEY);
    if (k == FS_CAT_KEY || (fs_cat.name[k] & FS_RAM_EXEC)) return -1;
    return fs_read(k, sink, 0, -1);
}
