/* Included only in the RAM loader of the Companion migration build.
 * The host serves a complete 1 MiB image. Its five staging sectors are
 * transport metadata, NEVER destination bytes. The resident SPL and
 * factory sector are compared, never written. */
#define MIG_TABLE 0xe0000u
#define MIG_RECEIPT 0xe4e00u
static uint8_t mig_meta[2048];

static int mig_sector(uint32_t off, uint32_t s, uint8_t *dst)
{
    for (unsigned j = 0; j < 4096; j += 512)
        if (ota_read(off + s*4096 + j, dst+j, 512)) return -1;
    return 0;
}

static int mig_session(void)
{
    static uint32_t target[256];
    static uint8_t receipt[16];
    uint32_t off, size, want, key, crc = 0;
    uint8_t *sec = ldr_sec, *cur = ldr_cur;
    if (ldr_head(ldr_hdr, sec, &off, &size, &want, &key) || size != 0x100000u || off != 1024)
        return -1;
    for (unsigned s = 0; s < 256; s++) {
        if (mig_sector(off, s, sec)) return -2;
        if (s == MIG_TABLE / 4096u)
            for (unsigned j = 0; j < sizeof mig_meta; j++) mig_meta[j] = sec[j];
        target[s] = ldr_crc32(sec, 4096);
        crc = ota_crc16(sec, 4096, crc);
        ldr_progress(s+1, 512);
    }
    if (crc != want || ota_rd32(mig_meta) != 0x344d3147u ||
        ota_rd32(mig_meta+4) != 1 || ldr_fread(MIG_RECEIPT, cur, sizeof receipt)) return -3;
    /* A durable receipt binds a retry (including a torn sector) to this
     * exact transaction. Before it exists every source CRC must match. */
    for (unsigned j = 0; j < sizeof receipt; j++) receipt[j] = mig_meta[8+j];
    int retry = ota_memeq(cur, receipt, sizeof receipt);
    if (receipt[0] != 'G' || receipt[1] != '4') return -4;
    for (unsigned s = 0; s < 256; s++) {
        if (s >= MIG_TABLE / 4096u && s < MIG_TABLE / 4096u + 5) continue;
        uint32_t old = ota_rd32(mig_meta + 24 + s*4);
        if (ldr_fread(s*4096, cur, 4096)) return -5;
        if (s < 4 || s == 255) {
            if (old != ldr_crc32(cur, 4096)) return -6;
        } else if (!retry && old != ldr_crc32(cur, 4096)) {
            /* A stale snapshot must leave the running installation bootable.
             * Only a completely blank receipt proves no write was started. */
            if (ldr_fread(MIG_RECEIPT, cur, sizeof receipt)) return -7;
            for (unsigned j = 0; j < sizeof receipt; j++) if (cur[j] != 255) return -7;
            ldr_record_clear();
            return ldr_erase(MIG_RECEIPT & ~4095u) ? -7 : 0;
        }
    }
    if (!retry && (ldr_prog(MIG_RECEIPT, receipt, sizeof receipt) ||
                   ldr_fread(MIG_RECEIPT, cur, sizeof receipt) ||
                   !ota_memeq(cur, receipt, sizeof receipt))) return -8;
    /* Publish the app directory last. Until all comparisons have passed,
     * retain OTA_RES so the resident SPL can return to this loader. */
    for (unsigned i = 5; i <= 255; i++) {
        unsigned s = i == 255 ? 4 : i;
        if (s >= MIG_TABLE / 4096u && s < MIG_TABLE / 4096u + 5) continue;
        if (ldr_fread(s*4096, cur, 4096)) return -9;
        if (ldr_crc32(cur, 4096) != target[s]) {
            if (mig_sector(off, s, sec) || ldr_crc32(sec, 4096) != target[s] ||
                ldr_write_sector(s*4096, sec, cur, 0)) return -10;
        }
        ldr_progress(257+i, 512);
    }
    for (unsigned j = 0; j < 4; j++) if (!ota_read(0xf0000000u, sec, 8)) break;
    ldr_record_clear();
    return ldr_erase(MIG_RECEIPT & ~4095u);
}
