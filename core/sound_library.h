#pragma once
#include "internal.h"

/* Shared SND2 / .pr prefix. No file parsing or filesystem IO on the audio path. */
typedef struct {
    char name[16];
    uint8_t engine, algorithm, display, knobs[4], listed;
    uint32_t identity; /* CRC32 of stable directory name; priority already sorted */
#ifndef G1_EXTENTS
    uint32_t program, module, packed, raw; /* volume-relative offsets and sizes */
#endif
} SoundEntry;
#ifdef G1_EXTENTS
_Static_assert(sizeof(SoundEntry) == 28, "preset prefix ABI");
extern SoundEntry sound_library[NINST + 1];
#ifdef G1_INIT
void sound_mount_extents(const uint64_t *names, uint64_t mixed, uint64_t drums);
#else
void sound_mount_extents(void);
#endif
#else
typedef struct {
    uint32_t magic, profile, length, count, samples, drums, sources, crc;
    SoundEntry entries[];
} SoundLibrary;
_Static_assert(sizeof(SoundEntry) == 44, "SND2 ABI");
extern const SoundLibrary *sound_library;
void sound_mount(const uint8_t *, unsigned);
#endif
extern const uint8_t *sound_samples, *sound_drums;
extern unsigned sound_count;
static inline const SoundEntry *sound_find(int i)
{
    if ((unsigned)i >= sound_count) return 0;
#ifdef G1_EXTENTS
    return sound_library + i;
#else
    return sound_library->entries + i;
#endif
}
void sound_draw(const SoundEntry *, const Vis *);
void sound_begin(const SoundEntry *, unsigned fallback);
void sound_end(void);
