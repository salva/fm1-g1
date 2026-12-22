/* G1FS SYS1: immutable, tightly packed files delivered with the executable.
 * The writable profile's page allocator and GC never own this volume.
 * Entries: key, offset, coded size, raw size (LE16), decoded CRC32. */
extern const uint8_t _g1_system[];
#define SYS_DIR (16u + 12u * SYS_FILES)

static int sys_unpack(const uint8_t *src, unsigned bytes, uint8_t *dst, unsigned size)
{
    unsigned at = 0, out = 0;
    while (out < size) {
        if (at >= bytes) return -1;
        unsigned flags = src[at++];
        for (unsigned bit = 1; bit < 256 && out < size; bit <<= 1) {
            if (flags & bit) {
                if (bytes - at < 2) return -1;
                unsigned token = src[at] | ((unsigned)src[at+1] << 8);
                at += 2;
                unsigned back = (token & 4095u) + 1, n = (token >> 12) + 3;
                if (back > out || n > size - out) return -1;
                while (n--) {
                    dst[out] = dst[out-back];
                    out++;
                }
            } else {
                if (at >= bytes) return -1;
                dst[out++] = src[at++];
            }
        }
    }
    return at == bytes ? 0 : -1;
}

static int sys_read(const uint8_t *volume, unsigned key, uint8_t *dst, unsigned capacity)
{
    /* Bind the entire directory (including every file CRC) to this build's
     * native word table. Never interpret a mismatched or partial payload. */
    if (!key || key > SYS_FILES || rd32(volume) != FS_SECTOR ||
        rd32(volume + 4) != 0x31535953u || rd32(volume + 8) != SYS_FILES ||
        rd32(volume + 12) != SYS_SIZE || crc32_of(volume, SYS_DIR) != SYS_DIRECTORY_CRC)
        return -1;
    const uint8_t *entry = volume + 16 + (key - 1) * 12;
    unsigned start = rd32(entry) >> 16, bytes = rd32(entry + 4) & 65535u;
    unsigned size = rd32(entry + 4) >> 16;
    if ((rd32(entry) & 65535u) != key || start < SYS_DIR || start > SYS_SIZE ||
        bytes > SYS_SIZE - start || !size || size > capacity ||
        sys_unpack(volume + start, bytes, dst, size) || crc32_of(dst, size) != rd32(entry + 8))
        return -1;
    return 0;
}

/* Control must never displace suspended Render code or borrow Storage's
 * scratch. The two tiny panel files stay hot; only instrument changes evict
 * the animation. No task switches or flash writes during cache fills. */
const uint8_t *g1_forth_file(unsigned key)
{
    static uint8_t art[SYS_ART_SIZE], transport[SYS_TRANSPORT_SIZE], buttons[SYS_BUTTONS_SIZE];
    static uint8_t current, have_transport, have_buttons;
    uint8_t *tag = &current, *dst = art;
    unsigned capacity = sizeof art;
    if (key == SYS_BUTTONS) {
        tag = &have_buttons; dst = buttons; capacity = sizeof buttons;
    } else if (key == SYS_TRANSPORT) {
        tag = &have_transport; dst = transport; capacity = sizeof transport;
    }
    if (!key || key > SYS_FILES) return 0;
    if (*tag != key) {
        *tag = 0;
        if (sys_read(_g1_system, key, dst, capacity)) return 0;
        *tag = (uint8_t)key;
    }
    return dst;
}
