#pragma once
#include "internal.h"

/* G1FS SND2, a host-managed user directory. All offsets are volume-relative.
 * The host binds executable content to this build, not to an engine ordinal
 * supplied by a project. No file parsing or filesystem IO on the audio path. */
typedef struct {
    char name[16];
    uint8_t engine, algorithm, display, knobs[4], listed;
    uint32_t identity; /* CRC32 of stable directory name; priority already sorted */
    uint32_t program, module, packed, raw;
} SoundEntry;
typedef struct {
    uint32_t magic, profile, length, count, samples, drums, sources, crc;
    SoundEntry entries[];
} SoundLibrary;
_Static_assert(sizeof(SoundEntry) == 44, "SND2 ABI");
extern const SoundLibrary *sound_library;
extern const uint8_t *sound_samples, *sound_drums;
extern unsigned sound_count;
static inline const SoundEntry *sound_find(int i)
{
    return (unsigned)i < sound_count ? sound_library->entries + i : 0;
}
void sound_draw(const SoundEntry *, const Vis *);
void sound_begin(const SoundEntry *, unsigned fallback);
void sound_end(void);
void sound_mount(const uint8_t *, unsigned);
