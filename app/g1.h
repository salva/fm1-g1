/* G1 v1, read-only snapshot. The platform and app are one translation unit.
 * The host simulator uses a deterministic test pattern, never a device dump. */
#define G1_PAGES 4096u
static struct {
    uint32_t token, usb, started, progress, next, crc;
    uint8_t page[256], wire[320];
} g1;

static void g1_crc7(uint8_t *out, uint32_t crc)
{
    unsigned i;
    for (i = 0; i < 5; i++, crc >>= 7)
        out[i] = (uint8_t)(crc & 127u);
}

static int g1_reply(const uint8_t *p, uint8_t status, const uint8_t *data, uint32_t n)
{
    uint8_t *w = g1.wire;
    uint32_t i, crc, end;
    w[0] = 0xF0;
    for (i = 0; i < 11; i++)
        w[1+i] = p[i];
    w[5] |= 32u;
    w[12] = status;
    crc = crc32_run(crc32_run(0xFFFFFFFFu, w+1, 12), data, n);
    end = 13u + ex_pack(w+13, data, n);
    g1_crc7(w+end, ~crc);
    w[end+5] = 0xF7;
    if (g1.token && plat_usb_session() != g1.usb)
        return 0;
#ifndef PLAT_HOST
    /* A full ring must not block Control or the watchdog. Hosts retry the
     * outstanding request. The script simulator drains inside send itself. */
    if (plat_sysex_room() < end+6)
        return 0;
#endif
    return plat_sysex_send(w, end+6) == 0;
}

static int g1_live(void)
{
    uint32_t now = plat_ms();
    if (g1.token && (!g1.usb || plat_usb_session() != g1.usb || now-g1.progress > 5000u ||
                     now-g1.started > 300000u))
        g1.token = 0;
    return g1.token != 0;
}

#ifdef G1_INIT
static unsigned startup_recovery;
#else
#define startup_recovery 0
#endif
static int g1_request(const uint8_t *p, uint32_t n)
{
    static const uint8_t info[] = "G1 " APP_VERSION " H1@144e131 1 1048576 256 "
#ifdef G1_DYNAMIC
        "4 READ";
#elif defined(G1_LIBRARY)
        "3 READ";
#else
        "2 READ";
#endif
    uint8_t sum[5], op;
    uint32_t token, index, i;
    if (n < 3 || p[0] != 0x7D || p[1] != 'g' || p[2] != '1')
        return 0;
    if (n != 16 || p[3] != 1)
        return 1;
    g1_crc7(sum, crc32_of(p, 11));
    for (i = 0; i < 5; i++)
        if (sum[i] != p[11+i])
            return 1;
    op = p[4];
    token = p[5] | (uint32_t)p[6]<<7 | (uint32_t)p[7]<<14 | (uint32_t)p[8]<<21;
    index = p[9] | (uint32_t)p[10]<<7;
    if (!token || (op != 'R' && index))
        return 1;
    g1_live();
    if (op == 'I') {
        g1_reply(p, 0, info, sizeof info-1);
    } else if (op == 'B') {
        if (g1.token) {
            g1_reply(p, g1.token == token && !g1.next ? 0 : 1, 0, 0);
        } else if (!startup_recovery && (work_busy() || ex.usb || keys_was || btn_was || !backup_quiet() ||
                   plat_ms()-g1_activity < 2000u || !h1_loop_quiet() ||
                   h1_voices_active() || h1_loop_dirty() || h1_state_dirty())) {
            g1_reply(p, 1, 0, 0);
        } else {
            g1.usb = plat_usb_session();
            g1.started = g1.progress = plat_ms();
            g1.crc = 0xFFFFFFFFu;
            g1.next = 0;
            g1.token = token;
            if (!g1_reply(p, 0, 0, 0))
                g1.token = 0;
        }
    } else if (token != g1.token) {
        g1_reply(p, 2, 0, 0);
    } else if (op == 'R' && index < G1_PAGES && (index == g1.next || index+1 == g1.next)) {
        if (index == g1.next) {
#ifdef PLAT_HOST
            for (i = 0; i < 256; i++)
                g1.page[i] = (uint8_t)(index ^ (index >> 8) ^ i);
#else
            if (!flash_ok || st_read(index*256u, g1.page, 256u)) {
                g1.token = 0;
                g1_reply(p, 4, 0, 0);
                return 1;
            }
#endif
            g1.crc = crc32_run(g1.crc, g1.page, 256);
            g1.next++;
            g1.progress = plat_ms();
        }
        /* Even on a failed send the previous page stays cached for retry. */
        g1_reply(p, 0, g1.page, 256);
    } else if (op == 'E' && g1.next == G1_PAGES) {
        uint8_t result[8];
        wr32(result, G1_PAGES*256u);
        wr32(result+4, ~g1.crc);
        if (g1_reply(p, 0, result, sizeof result))
            g1.token = 0; /* else retry END within the original deadline */
    } else if (op == 'A') {
        g1.token = 0;
        g1_reply(p, 0, 0, 0);
    } else {
        g1_reply(p, 3, 0, 0);
    }
    return 1;
}

#ifndef PLAT_HOST
/* Run BEFORE platform dispatch: even unrelated frames must be consumed
 * here, never passed to crash clear, OTA or another flash user. */
static int comms_exclusive(void)
{
    const uint8_t *p;
    uint32_t n;
    if (!g1.token)
        return 0;
    if (usb.ota_req || usb.uboot_req)
        g1.token = 0;
    else if (g1_live() && ota_frame_get(&p, &n)) {
        (void)app_sysex(p, n);
        ota_frame_done();
    }
    discard_midi(); /* entered with a token, even if dispatch just ended it */
    if (!g1_live())
        h1_toast("G1");
    return 1;
}
#endif

/* BEGIN has been released by the platform. Control owns presentation.
 * The simulator supplies subsequent requests between calls. */
static int g1_hold(void)
{
    if (g1.token)
        discard_midi(); /* first pass on device; each held simulator pass */
    if (!g1_live())
        return 0;
#ifndef PLAT_HOST
#ifdef G1_FREERTOS
    g1_lcd_fence();
#endif
    h1_toast("G1 USB BACKUP");
    h1_frame(plat_ms());
    present_picture();
#ifndef G1_FREERTOS
    while (comms_exclusive())
        fm1_wdt_feed();
#endif
#endif
    return 1;
}
