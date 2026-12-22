/* Bootstrap the read-only, directly mapped part of G1FS before starting
 * the engine. Journal scanning later checks each root against fs_pins. */
extern const uint8_t _g1_system[];
extern uint8_t _app_xip_end[];
extern unsigned sound_count;
void sound_mount_extents(void);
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

/* Bind all trusted programs to this build's native word tables. Only the
 * current animation owns mutable state. No file lookup on a steady scan. */
static const uint64_t program_names[] = G1_PROGRAMS;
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
    const uint8_t *app = fm1_xip_ptr(0x4000u);
    uintptr_t start = (uintptr_t)_g1_system, limit = (uintptr_t)_app_xip_end;
    g1_first = 0;
    fs_pins = (FsExtents){0};
    g1_art_reset();
    memset(panel_programs, 0, sizeof panel_programs);
    memset(&fs, 0, sizeof fs);
    for (unsigned i = 0; i < 35; ++i) fs.names[i] = fs_legacy_entry(i);
    if (start >= limit || limit-start < 20) return 0;
    unsigned total = rd32(_g1_system + 12);
    if (total > limit-start || rd32(app + 36) != 0x120 ||
        rd32(app + 40) != start - (uintptr_t)app - 0x120 + total ||
        rd32(_g1_system + 8) > 64 || fs_extent_mount(&fs_pins, _g1_system, total)) return 0;
    unsigned first = (0x4120u + rd32(app+40) + G1_SDK_BYTES + 4095u) >> 12;
    if (first < G1_MIN_SECTOR || first > G1_MAX_SECTOR) return 0;
    for (unsigned i = 0; i < PROGRAM_COUNT; ++i) {
        FsExtent f;
        if (fs_extent_lookup(&fs_pins, program_names[i], &f) ||
            f.crc != program_crc[i] || (f.name & FS_RAM_EXEC)) return 0;
        if (i < SYS_FILES) {
            if (!f.logical) return 0;
            panel_programs[i] = f.logical;
        }
    }
    sound_mount_extents();
    if (!sound_count || g1_plain_start(first << 12)) return 0;
    g1_first = first;
    return 1;
}
