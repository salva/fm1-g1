#pragma once
#include <stdint.h>

/* GFP1 ROOT bytes 40..47. Six low bits first, zero pads each field.
 * The dot is implicit. Flags are metadata, never part of name equality.
 * Use unsigned arithmetic even when bit 63 is set. */
typedef uint64_t FsName;
#define FS_NAME_AT 40
#define FS_NAME_MASK ((UINT64_C(1) << 60) - 1)
#define FS_COMPRESSED (UINT64_C(1) << 60)
#define FS_RAM_EXEC (UINT64_C(1) << 61)
#define FS_CONTIGUOUS (UINT64_C(1) << 62)
#define FS_RESERVED (UINT64_C(1) << 63)
static const char fs_alphabet[] = "\0abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";

/* Return zero for invalid input, never silently shorten a name. */
static inline FsName fs_name_pack(const char *text, unsigned flags)
{
    unsigned at = 0, ext = 0;
    FsName name = 0;
    if (!text || flags > 15) return 0;
    for (; *text; ++text) {
        if (*text == '.') {
            if (!at || ext) return 0;
            ext = 1;
            at = 8;
            continue;
        }
        if (at >= (ext ? 10u : 8u)) return 0;
        unsigned code = 1;
        while (code < 64 && fs_alphabet[code] != *text) ++code;
        if (code == 64) return 0;
        name |= (FsName)code << (6 * at++);
    }
    if (!at || (ext && at == 8)) return 0;
    name |= (FsName)flags << 60;
    return name == ~(FsName)0 ? 0 : name; /* erased legacy field */
}

static inline int fs_name_text(FsName name, char text[12])
{
    unsigned n = 0, pad = 0;
    if (!(name & 63) || name == ~(FsName)0) return 0;
    for (unsigned i = 0; i < 10; ++i, name >>= 6) {
        unsigned c = name & 63;
        if (i == 8) {
            pad = 0;
            if (c) text[n++] = '.';
        }
        if (!c) pad = 1;
        else if (pad) return 0;
        else text[n++] = fs_alphabet[c];
    }
    text[n] = 0;
    return 1;
}

/* Map legacy numbers to names, also used by the numbered project UI.
 * The low 60 bits are the identity; slot numbers never go on disk. */
static inline FsName fs_default_name(unsigned key)
{
    if (!key) return UINT64_C(0xd870000002d23d7); /* work.g1 */
    if (key == 33) return UINT64_C(0x1834c7389514153); /* settings.cf */
    if (key == 34) return UINT64_C(0x24201948f503046); /* factory.bi */
    if (key >= 64) return 0;
    return (53 + key / 10 + ((53 + key % 10) << 6)) |
           (key <= 32 ? ((FsName)7 << 48) | ((FsName)54 << 54) :
            key < 48 ? ((FsName)2 << 48) | ((FsName)9 << 54) :
                       ((FsName)19 << 48) | ((FsName)13 << 54));
}
/* Only legacy pages lack explicit flags. */
static inline FsName fs_legacy_entry(unsigned key)
{
    return fs_default_name(key) | (key < 48 && key != 33 ? FS_COMPRESSED : 0);
}
