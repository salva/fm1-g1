/* Host pilot. Include after app/g1fs.h. Rows are packed without leaf padding. */
#pragma once

typedef struct { uint8_t bytes[2873]; } Catalogue;
enum { CAT_ROW_BYTES = 17, CAT_SLOTS = 13 * 13 };
_Static_assert(sizeof(Catalogue) == CAT_SLOTS * CAT_ROW_BYTES, "catalogue layout");

static FsName cat_name(const Catalogue *c, unsigned id)
{
    if (!id || id > CAT_SLOTS) return 0;
    return fs_id(c->bytes + (id - 1) * CAT_ROW_BYTES);
}

static unsigned cat_parent(const Catalogue *c, unsigned id)
{
    if (!id || id > CAT_SLOTS) return 0;
    return c->bytes[(id - 1) * CAT_ROW_BYTES + 8];
}

static uint64_t cat_ref(const Catalogue *c, unsigned id)
{
    if (!id || id > CAT_SLOTS) return 0;
    return fs_id(c->bytes + (id - 1) * CAT_ROW_BYTES + 9);
}

static unsigned cat_find(const Catalogue *c, FsName name)
{
    FsName key = name & FS_NAME_MASK;
    if (key)
        for (unsigned id = 1; id <= CAT_SLOTS; ++id)
            if ((cat_name(c, id) & FS_NAME_MASK) == key) return id;
    return 0;
}

static int cat_validate(const Catalogue *c)
{
    char text[12];
    for (unsigned id = 1; id <= CAT_SLOTS; ++id) {
        FsName name = cat_name(c, id);
        unsigned parent = cat_parent(c, id);
        uint64_t ref = cat_ref(c, id);
        if (!name) {
            if (parent || ref) return FS_BAD;
            continue;
        }
        if ((name & FS_RESERVED) || !fs_name_text(name, text)) return FS_BAD;
        if (!ref) {
            if (name >> 48) return FS_BAD; /* no extension or flags on drawers */
        } else if (ref & FS_RESERVED) {
            if (!(name & FS_CONTIGUOUS) || ref == FS_RESERVED || ref > FS_RESERVED + 64)
                return FS_BAD;
        } else {
            /* The largest backing key carries into bit 60 when biased. */
            if ((name & FS_CONTIGUOUS) || ref - 1 > FS_NAME_MASK ||
                !fs_name_text(ref - 1, text)) return FS_BAD;
        }
        for (unsigned other = 1; other < id; ++other) {
            if (!((cat_name(c, other) ^ name) & FS_NAME_MASK)) return FS_BAD;
            if (ref && cat_ref(c, other) == ref) return FS_BAD;
        }
        /* A rooted path has at most CAT_SLOTS - 1 ancestors. */
        for (unsigned depth = 1; parent; ++depth) {
            if (depth >= CAT_SLOTS || !cat_name(c, parent) || cat_ref(c, parent))
                return FS_BAD;
            parent = cat_parent(c, parent);
        }
    }
    return FS_OK;
}

static int cat_set(Catalogue *c, unsigned id, FsName name, unsigned parent, uint64_t ref)
{
    if (!id || id > CAT_SLOTS || parent > CAT_SLOTS) return FS_BAD;
    uint8_t *row = c->bytes + (id - 1) * CAT_ROW_BYTES;
    uint8_t saved[CAT_ROW_BYTES];
    memcpy(saved, row, sizeof saved);
    fs_putid(row, name);
    row[8] = (uint8_t)parent;
    fs_putid(row + 9, ref);
    int status = cat_validate(c);
    if (status != FS_OK) memcpy(row, saved, sizeof saved);
    return status;
}
