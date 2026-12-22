/* Bootstrap the read-only, directly mapped part of G1FS before starting
 * the engine. Journal scanning later checks each root against fs_pins. */
extern const uint8_t _g1_system[];
extern uint8_t _app_xip_end[];
extern unsigned sound_count;
#ifdef G1_INIT
#include "startup.h"
#if G1_CTL_VM
#include "../core/artcell.h"
#include "control_abi.h"
#include "ctl.h"
#endif
void sound_mount_extents(const uint64_t *, uint64_t, uint64_t);
static G1Launch launch;
static unsigned startup_size;
/* One journal fragment. Its decoded bytes remain in fs.raw until the next IO. */
static int startup_sink(unsigned at, const uint8_t *src, unsigned n)
{
    if (at || src != fs.raw || n >= FS_CHUNK) return -1;
    startup_size = n;
    return 0;
}
#else
void sound_mount_extents(void);
#endif
extern uint8_t *art_reserve_file(unsigned owner, unsigned size);

const uint8_t *g1_file_raw(uint64_t name, unsigned expected_size)
{
    FsExtent f;
    if (fs_extent_lookup(&fs_pins, name, &f) || f.size != expected_size ||
        (f.name & FS_RAM_EXEC)) return 0;
    return f.logical;
}

int g1_file_copy(uint64_t name, uint8_t *dst, unsigned capacity, int executable)
{
    FsExtent f;
    if (fs_extent_lookup(&fs_pins, name, &f) || !!(f.name & FS_RAM_EXEC) != executable ||
        fs_extent_copy(&f, dst, capacity)) return -1;
    return (int)f.size;
}

#if G1_CATALOGUE
/* The generated program table excludes Moon. Bind the C4 display and
 * PI32v2 extension by logical content, independent of names and packing.
 * GFX2 mount has already verified both logical CRCs against the bytes. */
int g1_moon_abi(uint64_t program, uint64_t module)
{
    FsExtent f;
    return !fs_extent_lookup(&fs_pins, program, &f) && !(f.name & FS_RAM_EXEC) &&
           f.size == 41 && f.crc == 0x8ee88675u &&
           !fs_extent_lookup(&fs_pins, module, &f) && (f.name & FS_RAM_EXEC) &&
           f.size == 88 && f.crc == 0x96c446ceu;
}
#endif

/* Bind all trusted programs to this build's native word tables. Only the
 * current animation owns mutable state. No file lookup on a steady scan. */
#ifdef G1_INIT
#define program_names launch.program
#else
static const uint64_t program_names[] = G1_PROGRAMS;
#endif
static const uint32_t program_crc[] = G1_PROGRAM_CRC;
#define PROGRAM_COUNT (sizeof program_names / sizeof *program_names)
static const uint8_t *panel_programs[SYS_FILES];
static const uint8_t *active_art;
static unsigned art_owner;

void g1_art_reset(void) { art_owner = 0; active_art = 0; }

const uint8_t *g1_forth_file(unsigned key)
{
    if (key && key <= SYS_FILES) return panel_programs[key-1];
    return key == art_owner ? active_art : 0;
}

const uint8_t *g1_forth_prepare(unsigned key)
{
    if (key <= SYS_FILES || key == art_owner) return g1_forth_file(key);
    if (key > PROGRAM_COUNT) return 0;
    FsExtent f;
    g1_art_reset();
    if (fs_extent_lookup(&fs_pins, program_names[key-1], &f)) return 0;
    uint8_t *state_end = art_reserve_file(key-SYS_FILES-1, f.size);
    if (!state_end) return 0;
    /* Avoid fetching bytecode and the interpreter through the same XIP
     * cache on every dispatch. The active arena already has this space. */
    if (fs_extent_copy(&f, state_end, f.size)) return 0;
    active_art = state_end;
    art_owner = key;
    return active_art;
}

static int g1_system_start(void)
{
#if G1_CTL_VM
    ctl_bind(0, 0);
#endif
    const uint8_t *app = fm1_xip_ptr(0x4000u);
#if G1_CATALOGUE
    sound_count = 0;
#endif
    g1_first = 0;
    fs_pins = (FsExtents){0};
    g1_art_reset();
    memset(panel_programs, 0, sizeof panel_programs);
    memset(&fs, 0, sizeof fs);
    for (unsigned i = 0; i < 35; ++i) fs.names[i] = fs_legacy_entry(i);
#ifdef G1_KERNEL
    /* Even the rounded SDK end must be below the legacy journal range.
     * Bound n before arithmetic, then check the link before reading the tag. */
    unsigned n = rd32(app + 40);
    if (rd32(app + 36) != 0x120 || n < 8 ||
        n > ((G1_MIN_SECTOR - 1) << 12) - 0x4120u - G1_SDK_BYTES ||
#if G1_CTL_VM
        n < 16 || fm1_xip_ptr(0x4120u + n - 16) != _g1_system ||
        memcmp(_g1_system, "G1CTL001G1CAT001", 16)) return 0;
#else
        fm1_xip_ptr(0x4120u + n - 8) != _g1_system ||
#if G1_CATALOGUE
        memcmp(_g1_system, "G1CAT001", 8)) return 0;
#else
        memcmp(_g1_system, "G1KERN01", 8)) return 0;
#endif
#endif
    /* The SDK bound above leaves room for the entire header. The volume
     * is independent of the app slot and mapped up to the map-4 ceiling. */
    unsigned off = (0x4120u + n + G1_SDK_BYTES + 31u) & ~31u;
    const uint8_t *volume = fm1_xip_ptr(off);
    unsigned total = rd32(volume + 12);
    if (total > (G1_MAX_SECTOR << 12) - off ||
        fs_extent_mount(&fs_pins, volume, total)) return 0;
    unsigned first = (off + total + 4095u) >> 12;
#else
    uintptr_t start = (uintptr_t)_g1_system, limit = (uintptr_t)_app_xip_end;
#ifdef G1_INIT
    if (start >= limit || limit-start < 28 || memcmp(_g1_system, "G1INIT01", 8)) return 0;
    start += 8;
#endif
    if (start >= limit || limit-start < 20) return 0;
    const uint8_t *volume = (const uint8_t *)start;
    unsigned total = rd32(volume + 12);
    if (total > limit-start || rd32(app + 36) != 0x120 ||
        rd32(app + 40) != start - (uintptr_t)app - 0x120 + total ||
        rd32(volume + 8) > 64 || fs_extent_mount(&fs_pins, volume, total)) return 0;
    unsigned first = (0x4120u + rd32(app+40) + G1_SDK_BYTES + 4095u) >> 12;
#endif
    if (first < G1_MIN_SECTOR || first > G1_MAX_SECTOR) return 0;
#ifdef G1_INIT
    if (g1_plain_start(first << 12)) return 0;
    g1_first = first;
    startup_size = 0;
    if (fs_mount() || !fs.root[FS_WORK]) return 0;
#if G1_CATALOGUE
    if (fs_catalogue_mount() ||
        fs_read_visible(fs_name_pack("startup.fs", 0), startup_sink) || fs.blocked) return 0;
#else
    if (fs_read_name(fs_name_pack("startup.fs", 0), startup_sink)) return 0;
#endif
    if (!startup_size || !startup_run(&launch, fs.raw, startup_size)) return 0;
#if G1_CTL_VM
    FsExtent ctl;
    if (fs_extent_lookup(&fs_pins, launch.control, &ctl) || !ctl.logical ||
        (ctl.name & FS_RAM_EXEC) || !ctl_bind(ctl.logical, ctl.size)) return 0;
#endif
    _Static_assert(PROGRAM_COUNT == sizeof program_crc / sizeof *program_crc, "startup ABI");
#endif
    for (unsigned i = 0; i < PROGRAM_COUNT; ++i) {
        FsExtent f;
        if (fs_extent_lookup(&fs_pins, program_names[i], &f) ||
            f.crc != program_crc[i] || (f.name & FS_RAM_EXEC)) return 0;
        if (i < SYS_FILES) {
            if (!f.logical) return 0;
            panel_programs[i] = f.logical;
        }
    }
#ifdef G1_INIT
    sound_mount_extents(launch.preset, launch.mixed, launch.drums);
    return sound_count != 0;
#else
    sound_mount_extents();
    if (!sound_count || g1_plain_start(first << 12)) return 0;
    g1_first = first;
    return 1;
#endif
}
