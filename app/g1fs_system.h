/* G1FS SYS2: immutable, tightly packed files delivered with the executable.
 * The writable profile's page allocator and GC never own this volume.
 * Entries: key, offset, coded size, raw size (LE16), decoded CRC32. */
extern const uint8_t _g1_system[];
#define SYS_TABLE (16u + 12u * SYS_FILES)
#define SYS_DIR (SYS_TABLE + 32u + 576u)

/* One shared canonical Huffman table in flash. Read MSB first. A symbol
 * consumes at most 16 bits, then a match needs at most 4 + 15 more.
 * The reservoir never holds more than 26 bits. No RAM dictionary. */
static int sys_unpack(const uint8_t *table, const uint8_t *src, unsigned bytes, uint8_t *dst,
                      unsigned size, void (*checkpoint)(void))
{
    unsigned at = 0, out = 0, bits = 0, left = 0, next = 512;
    while (out < size) {
        if (out >= next) {
            if (checkpoint) checkpoint();
            next += 512;
        }
        while (left < 16 && at < bytes) {
            bits = bits << 8 | src[at++];
            left += 8;
        }
        unsigned first = 0, index = 0, width = 1;
        for (;; ++width) {
            if (width > left || width > 16) return -1;
            unsigned count = table[2*width-2] | (unsigned)table[2*width-1] << 8;
            unsigned code = (bits >> (left-width)) & ((1u << width) - 1);
            if (code - first < count) {
                index += code - first;
                break;
            }
            index += count;
            first = (first + count) << 1;
        }
        if (index >= 288) return -1;
        left -= width;
        unsigned symbol = table[32+2*index] | (unsigned)table[33+2*index] << 8;
        if (symbol < 256) {
            dst[out++] = (uint8_t)symbol;
            continue;
        }
        while (left < 19 && at < bytes) {
            bits = bits << 8 | src[at++];
            left += 8;
        }
        if (left < 4) return -1;
        left -= 4;
        unsigned extra = (bits >> left) & 15u;
        if (extra > left) return -1;
        left -= extra;
        unsigned high = 1u << extra;
        unsigned back = high | ((bits >> left) & (high - 1));
        unsigned n = symbol - 254;
        if (back > out || n > size - out) return -1;
        while (n--) {
            dst[out] = dst[out-back];
            out++;
        }
    }
    return at == bytes && left < 8 && !(bits & ((1u << left) - 1)) ? 0 : -1;
}

static int sys_read(const uint8_t *volume, unsigned key, uint8_t *dst, unsigned capacity,
                    void (*checkpoint)(void))
{
    /* Bind the entire directory (including every file CRC) to this build's
     * native word table. Never interpret a mismatched or partial payload. */
    if (!key || key > SYS_FILES || rd32(volume) != FS_SECTOR ||
        rd32(volume + 4) != 0x32535953u || rd32(volume + 8) != SYS_FILES ||
        rd32(volume + 12) != SYS_SIZE || crc32_of(volume, SYS_DIR) != SYS_DIRECTORY_CRC)
        return -1;
    const uint8_t *entry = volume + 16 + (key - 1) * 12;
    unsigned start = rd32(entry) >> 16, bytes = rd32(entry + 4) & 65535u;
    unsigned size = rd32(entry + 4) >> 16;
    if ((rd32(entry) & 65535u) != key || start < SYS_DIR || start > SYS_SIZE ||
        bytes > SYS_SIZE - start || !size || size > capacity ||
        sys_unpack(volume + SYS_TABLE, volume + start, bytes, dst, size, checkpoint) ||
        crc32_of(dst, size) != rd32(entry + 8))
        return -1;
    return 0;
}

/* Control must never displace suspended Render code or borrow Storage's
 * scratch. The two tiny panel files stay hot; only instrument changes evict
 * the animation. Render may yield during decoding; Control never does.
 * The tag remains invalid until the entire file passes its CRC. */
extern void (*g_poll_fn)(void);
#ifdef G1_ART_FILES
extern uint8_t *art_reserve_file(unsigned owner, unsigned size);
static uint8_t art_owner;
static const uint8_t *active_art;
void g1_art_reset(void) { art_owner = 0; active_art = 0; }
#endif
#ifdef G1_ART_FILES
static const uint8_t *forth_lookup(unsigned key, int prepare)
#else
const uint8_t *g1_forth_file(unsigned key)
#endif
{
    static uint8_t transport[SYS_TRANSPORT_SIZE], buttons[SYS_BUTTONS_SIZE];
    static uint8_t policy[SYS_POLICY_SIZE], have_policy;
#ifdef G1_ART_FILES
    uint8_t *dst = 0;
    unsigned capacity = 0;
#else
    static uint8_t art[SYS_ART_SIZE];
    uint8_t *dst = art;
    unsigned capacity = sizeof art;
#endif
    static uint8_t current, have_transport, have_buttons;
    uint8_t *tag = &current;
    if (key == SYS_POLICY) {
        tag = &have_policy; dst = policy; capacity = sizeof policy;
    } else if (key == SYS_BUTTONS) {
        tag = &have_buttons; dst = buttons; capacity = sizeof buttons;
    } else if (key == SYS_TRANSPORT) {
        tag = &have_transport; dst = transport; capacity = sizeof transport;
    }
#ifdef G1_ART_CRC
    if (key > SYS_FILES) {
        extern const uint8_t *sound_art_file(unsigned);
        static const uint32_t expected[] = G1_ART_CRC;
        if (art_owner == key) return active_art;
        if (!prepare) return 0;
        unsigned owner = key - SYS_FILES - 1;
        if (owner >= sizeof expected / sizeof *expected) return 0;
        const uint8_t *file = sound_art_file(owner);
        if (!file) return 0;
        unsigned n = rd32(file) & 65535u;
        g1_art_reset();
        uint8_t *art = art_reserve_file(owner, n);
        if (!art) return 0;
        if (crc32_of(_g1_system, SYS_DIR) != SYS_DIRECTORY_CRC ||
            sys_unpack(_g1_system + SYS_TABLE, file+4, rd32(file) >> 16, art, n, g_poll_fn) ||
            crc32_of(art, n) != expected[owner]) return 0;
        active_art = art;
        art_owner = (uint8_t)key;
        return art;
    }
#endif
    if (!key || key > SYS_FILES) return 0;
    if (*tag != key) {
#ifdef G1_ART_FILES
        if (!prepare) return 0;
#endif
        *tag = 0;
        if (sys_read(_g1_system, key, dst, capacity, tag == &current ? g_poll_fn : 0)) return 0;
        *tag = (uint8_t)key;
    }
    return dst;
}
#ifdef G1_ART_FILES
/* Only initialization may acquire storage or decompress. A failed
 * session remains unavailable until the next explicit selection. */
const uint8_t *g1_forth_prepare(unsigned key) { return forth_lookup(key, 1); }
const uint8_t *g1_forth_file(unsigned key) { return forth_lookup(key, 0); }
#endif
